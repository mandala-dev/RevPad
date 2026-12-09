#include "CodeReview.h"
#include "ExecutablePath.h"
#include "../Review/ProjectTools.h"
#include "../Review/Scanner.h"

#include <fstream>
#include <mutex>
#include <vector>

namespace
{
std::string utf8(const std::wstring& text)
{
    std::vector<gunichar> codepoints(text.begin(), text.end());
    if (codepoints.empty())
        return {};
    auto* converted = g_ucs4_to_utf8(codepoints.data(), codepoints.size(), nullptr, nullptr, nullptr);
    std::string result(converted ? converted : "");
    g_free(converted);
    return result;
}

struct ScanJob
{
    std::filesystem::path root, engine, active;
    bool build = false;
    std::atomic_bool stop{false};
    std::mutex mutex;
    std::vector<Finding> pending;
    std::string status;
    bool complete = false;
    bool inGit = false;
};

struct Review
{
    GtkWindow* parent;
    GtkWidget* frame;
    GtkWidget* status;
    GtkWidget* showAll;
    GtkWidget *stop, *first, *second;
    GtkTextBuffer* preview;
    GtkTreeView* view;
    GtkTreeModelFilter* filter;
    GtkListStore* store;
    OpenReviewLocation open;
    std::shared_ptr<ScanJob> job;
    std::vector<Finding> findings;
    guint timer{};
    std::string progress;
};

void run(GTask* task, gpointer, gpointer data, GCancellable*)
{
    auto& job = **static_cast<std::shared_ptr<ScanJob>*>(data);
    bool inGit = false;
    std::string summary;
    try
    {
        auto report = [&](Finding finding) {
            std::lock_guard lock(job.mutex);
            job.pending.push_back(std::move(finding));
        };
        auto status = [&](std::wstring progress) {
            std::lock_guard lock(job.mutex);
            job.status = utf8(progress);
        };
        summary = utf8(job.build ? BuildProject(job.root, job.active, job.stop, report, status) :
            Scan(job.root, job.engine, job.stop, inGit, report, status));
    }
    catch (const std::exception& error)
    {
        summary = error.what();
    }
    {
        std::lock_guard lock(job.mutex);
        job.status = job.stop ? (job.build ? "Build stopped." : "Scan stopped.") : std::move(summary);
        job.inGit = inGit;
        job.complete = true;
    }
    g_task_return_boolean(task, TRUE);
}

void updateCount(Review& review)
{
    auto visible = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(review.filter), nullptr);
    auto text = review.job->build ? review.progress : review.progress + "   |   " + std::to_string(visible) + " of " +
                std::to_string(review.findings.size()) + " findings";
    gtk_label_set_text(GTK_LABEL(review.status), text.c_str());
}

const Finding* selected(Review& review)
{
    GtkTreeIter iter;
    auto* selection = gtk_tree_view_get_selection(review.view);
    if (!gtk_tree_selection_get_selected(selection, nullptr, &iter))
        return nullptr;
    int index;
    gtk_tree_model_get(GTK_TREE_MODEL(review.filter), &iter, 4, &index, -1);
    return &review.findings.at(index);
}

std::string locationText(const Spot& spot)
{
    if (spot.file.empty())
        return {};
    auto* path = g_filename_display_name(spot.file.c_str());
    auto text = std::string(path) + ":" + std::to_string(spot.line);
    g_free(path);
    return text;
}

void updateSelection(Review& review)
{
    auto* finding = selected(review);
    gtk_widget_set_sensitive(review.first, finding && !finding->first.file.empty());
    gtk_widget_set_sensitive(review.second, finding && !finding->other.file.empty());
    std::string text;
    if (finding)
    {
        if (review.job->build) text = utf8(finding->detail) + "\n";
        for (auto* spot : {&finding->first, &finding->other})
        {
            if (spot->file.empty()) continue;
            text += locationText(*spot) + "\n";
            std::ifstream input(review.job->root / spot->file);
            std::string line;
            for (int i = 1; i <= std::min(spot->end, spot->line + 3) && std::getline(input, line); ++i)
            {
                if (i < spot->line) continue;
                if (!line.empty() && line.back() == '\r') line.pop_back();
                auto* valid = g_utf8_make_valid(line.data(), line.size());
                text += valid;
                text += '\n';
                g_free(valid);
            }
        }
    }
    gtk_text_buffer_set_text(review.preview, text.data(), text.size());
}

gboolean refresh(gpointer data)
{
    auto& review = *static_cast<Review*>(data);
    auto& job = *review.job;
    std::vector<Finding> pending;
    std::string status;
    bool complete, inGit;
    {
        std::lock_guard lock(job.mutex);
        job.pending.swap(pending);
        status = job.status;
        complete = job.complete;
        inGit = job.inGit;
    }
    review.progress = std::move(status);
    for (auto& f : pending)
    {
        int index = review.findings.size();
        auto& finding = review.findings.emplace_back(std::move(f));
        gtk_list_store_insert_with_values(review.store, nullptr, -1, 0, utf8(finding.kind).c_str(),
            1, utf8(finding.detail).c_str(), 2, locationText(finding.first).c_str(), 3, locationText(finding.other).c_str(),
            4, index, 5, finding.first.changed || finding.other.changed, -1);
    }
    if (complete)
    {
        review.timer = 0;
        gtk_widget_set_sensitive(review.stop, FALSE);
        if (!inGit)
        {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(review.showAll), TRUE);
            gtk_widget_set_sensitive(review.showAll, FALSE);
        }
    }
    updateCount(review);
    return !complete;
}

void jump(Review& review, bool other)
{
    auto* finding = selected(review);
    if (!finding)
        return;
    const auto& spot = other ? finding->other : finding->first;
    if (spot.file.empty())
        return;
    auto path = review.job->root / spot.file;
    auto* file = g_file_new_for_path(path.c_str());
    review.open(gtk_window_get_application(review.parent), file, spot.line);
    g_object_unref(file);
}
}

void showCodeReview(GtkWindow* parent, GFile* folder, GFile* active, bool build, OpenReviewLocation open)
{
    const char* key = build ? "project-build" : "code-review";
    auto* path = folder ? g_file_get_path(folder) : nullptr;
    auto* activePath = active ? g_file_get_path(active) : nullptr;
    std::error_code ec;
    auto executable = executablePath(ec);
#ifdef __APPLE__
    auto bundled = executable.parent_path().parent_path() / "Resources/cppcheck/cppcheck";
#else
    const auto bin = executable.parent_path();
    const auto enginePath = "libexec/revpad/cppcheck/cppcheck";
    auto bundled = bin.parent_path() / enginePath;
    if (!g_file_test(bundled.c_str(), G_FILE_TEST_IS_EXECUTABLE))
        bundled = bin / enginePath; // Uninstalled build tree.
#endif
    auto* engine = !ec && g_file_test(bundled.c_str(), G_FILE_TEST_IS_EXECUTABLE) ?
        g_strdup(bundled.c_str()) : g_find_program_in_path("cppcheck");
    if (!path && !activePath)
    {
        auto* message = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_CLOSE,
            "%s", "Choose a local project folder.");
        gtk_dialog_run(GTK_DIALOG(message));
        gtk_widget_destroy(message);
        g_free(path);
        g_free(engine);
        return;
    }
    auto job = std::make_shared<ScanJob>();
    try { job->root = path ? std::filesystem::path(path) : ProjectFolderForFile(activePath); }
    catch (const std::exception&) { job->root = std::filesystem::path(activePath).parent_path(); }
    job->engine = engine ? engine : "";
    job->build = build;
    if (activePath) job->active = activePath;
    g_free(activePath);
    g_free(path);
    g_free(engine);
    if (auto* existing = g_object_get_data(G_OBJECT(parent), key))
    {
        auto* review = static_cast<Review*>(g_object_get_data(G_OBJECT(existing), "review"));
        if (review->job->root == job->root && (!build || review->timer))
        {
            gtk_window_present(GTK_WINDOW(existing));
            return;
        }
        gtk_widget_destroy(GTK_WIDGET(existing));
    }
    auto* dialog = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(dialog), build ? "Build Output" : "Code Review");
    gtk_window_set_transient_for(GTK_WINDOW(dialog), parent);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 900, 480);
    auto* layout = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(layout), 8);
    gtk_container_add(GTK_CONTAINER(dialog), layout);
    auto* status = gtk_label_new(build ? "Starting build…" : "Starting review…");
    gtk_label_set_ellipsize(GTK_LABEL(status), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_halign(status, GTK_ALIGN_START);
    gtk_container_add(GTK_CONTAINER(layout), status);
    auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_container_add(GTK_CONTAINER(layout), row);
    auto* showAll = gtk_check_button_new_with_label("Show all findings");
    gtk_container_add(GTK_CONTAINER(row), showAll);
    auto* stop = gtk_button_new_with_label(build ? "Stop build" : "Stop scan");
    gtk_container_add(GTK_CONTAINER(row), stop);
    auto* first = gtk_button_new_with_label("Open location");
    gtk_container_add(GTK_CONTAINER(row), first);
    auto* second = gtk_button_new_with_label("Open duplicate");
    gtk_container_add(GTK_CONTAINER(row), second);
    auto* store = gtk_list_store_new(6, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT, G_TYPE_BOOLEAN);
    auto* filter = GTK_TREE_MODEL_FILTER(gtk_tree_model_filter_new(GTK_TREE_MODEL(store), nullptr));
    auto* view = GTK_TREE_VIEW(gtk_tree_view_new_with_model(GTK_TREE_MODEL(filter)));
    g_object_unref(filter);
    g_object_unref(store);
    auto* preview = gtk_text_view_new();
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(preview), TRUE);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(preview), FALSE);
    auto* review = new Review{parent, dialog, status, showAll, stop, first, second,
                              gtk_text_view_get_buffer(GTK_TEXT_VIEW(preview)), view, filter, store, open, job, {}};
    gtk_tree_model_filter_set_visible_func(filter, +[](GtkTreeModel* model, GtkTreeIter* iter, gpointer data) -> gboolean {
        auto& review = *static_cast<Review*>(data);
        gboolean changed;
        gtk_tree_model_get(model, iter, 5, &changed, -1);
        return changed || gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(review.showAll));
    }, review, nullptr);
    g_signal_connect_swapped(showAll, "toggled", G_CALLBACK(gtk_tree_model_filter_refilter), filter);
    g_signal_connect_swapped(showAll, "toggled", G_CALLBACK(+[](Review* review) { updateCount(*review); }), review);
    g_signal_connect_swapped(gtk_tree_view_get_selection(view), "changed",
                             G_CALLBACK(+[](Review* review) { updateSelection(*review); }), review);
    const char* labels[] = {"Finding", "Detail", "Location", "Other location"};
    for (int i = build ? 1 : 0; i < (build ? 3 : 4); ++i)
        gtk_tree_view_insert_column_with_attributes(view, -1, build && i == 1 ? "Build output" : labels[i], gtk_cell_renderer_text_new(), "text", i, nullptr);
    auto* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_container_add(GTK_CONTAINER(scroll), GTK_WIDGET(view));
    auto* previewScroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_container_add(GTK_CONTAINER(previewScroll), preview);
    auto* panes = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_paned_pack1(GTK_PANED(panes), scroll, TRUE, FALSE);
    gtk_paned_pack2(GTK_PANED(panes), previewScroll, TRUE, FALSE);
    gtk_paned_set_position(GTK_PANED(panes), 255);
    gtk_box_pack_start(GTK_BOX(layout), panes, TRUE, TRUE, 0);
    updateSelection(*review);
    g_signal_connect(stop, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer data) {
        static_cast<Review*>(data)->job->stop = true;
        gtk_widget_set_sensitive(GTK_WIDGET(button), FALSE);
    }), review);
    g_signal_connect(first, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) { jump(*static_cast<Review*>(data), false); }), review);
    g_signal_connect(second, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) { jump(*static_cast<Review*>(data), true); }), review);
    g_signal_connect(view, "row-activated", G_CALLBACK(+[](GtkTreeView*, GtkTreePath*, GtkTreeViewColumn*, gpointer data) {
        jump(*static_cast<Review*>(data), false);
    }), review);
    if (build)
    {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(showAll), TRUE);
        gtk_widget_set_no_show_all(showAll, TRUE);
        gtk_widget_set_no_show_all(second, TRUE);
    }
    g_object_set_data(G_OBJECT(parent), key, dialog);
    g_object_set_data_full(G_OBJECT(dialog), "review", review, [](gpointer data) { delete static_cast<Review*>(data); });
    g_signal_connect(dialog, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer data) {
        auto& review = *static_cast<Review*>(data);
        g_signal_handlers_disconnect_by_data(gtk_tree_view_get_selection(review.view), data);
        review.job->stop = true;
        if (review.timer)
            g_source_remove(review.timer);
        g_object_set_data(G_OBJECT(review.parent), review.job->build ? "project-build" : "code-review", nullptr);
    }), review);
    review->timer = g_timeout_add(100, refresh, review);
    auto* task = g_task_new(nullptr, nullptr, nullptr, nullptr);
    g_task_set_task_data(task, new std::shared_ptr<ScanJob>(job), [](gpointer data) {
        delete static_cast<std::shared_ptr<ScanJob>*>(data);
    });
    g_task_run_in_thread(task, run);
    g_object_unref(task);
    gtk_widget_show_all(dialog);
}
