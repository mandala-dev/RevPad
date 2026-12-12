#include "../../src/gtk/Application.h"
#include "../../src/Review/ProjectTools.h"
#include "../../src/Review/ScannerPlatform.h"
#include "../../src/gtk/ExecutablePath.h"
#include "../../src/gtk/Language.h"
#include "../../src/gtk/SpellCheck.h"
#include "../../src/gtk/Drafts.h"
#include "../../src/gtk/Print.h"
#include "../../src/gtk/Preferences.h"
#include "../../src/gtk/WorkspaceGit.h"
#include "../../src/gtk/Workspace.h"
#include "../../src/EditorHistory.h"
#include "../../src/IncludeGraph.h"
#include "Scintilla.h"
#include "ScintillaWidget.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace
{
void check(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

struct Fixture
{
    fs::path home;
    Fixture()
    {
        // GIO requires the trash and source to share the home filesystem.
        auto directory = (fs::path(g_get_home_dir()) / ".revpad-test-XXXXXX").string();
        check(g_mkdtemp(directory.data()), "Could not create fixture");
        home = directory;
        g_setenv("XDG_CONFIG_HOME", (home / "config").c_str(), TRUE);
        g_setenv("XDG_DATA_HOME", (home / "data").c_str(), TRUE);
        g_setenv("GSETTINGS_BACKEND", "memory", TRUE);
    }
    ~Fixture() { std::error_code ec; fs::remove_all(home, ec); }
};

void git(const fs::path& cwd, std::initializer_list<const char*> args)
{
    std::vector<char*> command{const_cast<char*>("git")};
    for (auto arg : args)
        command.push_back(const_cast<char*>(arg));
    command.push_back(nullptr);
    int status;
    check(g_spawn_sync(cwd.c_str(), command.data(), nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
                       nullptr, nullptr, &status, nullptr) && status == 0, "Git fixture setup failed");
}

GtkWidget* childOfType(GtkWidget* root, GType type, const char* name = nullptr)
{
    if (G_TYPE_CHECK_INSTANCE_TYPE(root, type) && (!name || g_str_equal(name, gtk_widget_get_name(root))))
        return root;
    if (!GTK_IS_CONTAINER(root))
        return nullptr;
    auto* children = gtk_container_get_children(GTK_CONTAINER(root));
    GtkWidget* result = nullptr;
    for (auto* i = children; i && !result; i = i->next)
        result = childOfType(GTK_WIDGET(i->data), type, name);
    g_list_free(children);
    return result;
}

Scintilla::ScintillaCall editor(GtkNotebook* book)
{
    auto* page = gtk_notebook_get_nth_page(book, gtk_notebook_get_current_page(book));
    auto* widget = childOfType(page, SCINTILLA_TYPE_OBJECT);
    check(widget, "Active page has no Scintilla editor");
    auto* sci = SCINTILLA_OBJECT(widget);
    Scintilla::ScintillaCall result;
    result.SetFnPtr(reinterpret_cast<Scintilla::FunctionDirect>(
        scintilla_object_send_message(sci, SCI_GETDIRECTSTATUSFUNCTION, 0, 0)),
        scintilla_object_send_message(sci, SCI_GETDIRECTPOINTER, 0, 0));
    return result;
}

void open(GtkApplication* app, const fs::path& path)
{
    auto* file = g_file_new_for_path(path.c_str());
    g_application_open(G_APPLICATION(app), &file, 1, "");
    g_object_unref(file);
}

template<class Predicate>
void waitFor(Predicate predicate, const char* message, int seconds = 5)
{
    auto deadline = g_get_monotonic_time() + seconds * G_TIME_SPAN_SECOND;
    while (!predicate() && g_get_monotonic_time() < deadline)
    {
        while (g_main_context_iteration(nullptr, FALSE)) {}
        g_usleep(5000);
    }
    check(predicate(), message);
}

void checkReview(const fs::path& home)
{
    auto root = home / "review workspace";
    fs::create_directory(root);
    std::ofstream(root / "first.cpp") << "int area(int width,int height) {\n if(width>37) return width*height;\n return width+1;\n}\n";
    std::ofstream(root / "second.cpp") << "int copy(int w,int h) {\n if(w>37) return w*h;\n return w+1;\n}\n";
    auto* app = createRevPadApplication();
    g_application_set_flags(G_APPLICATION(app), static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE));
    check(g_application_register(G_APPLICATION(app), nullptr, nullptr), "Could not register review application");
    open(app, root);
    auto* frame = gtk_application_get_active_window(app);
    g_action_group_activate_action(G_ACTION_GROUP(frame), "review", nullptr);
    auto* dialog = GTK_WIDGET(g_object_get_data(G_OBJECT(frame), "code-review"));
    check(dialog, "The review action did not open a review window");
    auto* showAll = GTK_TOGGLE_BUTTON(childOfType(dialog, GTK_TYPE_CHECK_BUTTON));
    auto* view = GTK_TREE_VIEW(childOfType(dialog, GTK_TYPE_TREE_VIEW));
    waitFor([&] { return !gtk_widget_get_sensitive(GTK_WIDGET(showAll)); }, "Non-Git review did not finish", 25);
    check(gtk_toggle_button_get_active(showAll), "Non-Git review did not show all findings");
    auto* model = gtk_tree_view_get_model(view);
    GtkTreeIter iter;
    bool duplicate = false;
    for (bool valid = gtk_tree_model_get_iter_first(model, &iter); valid; valid = gtk_tree_model_iter_next(model, &iter))
    {
        char* kind = nullptr;
        gtk_tree_model_get(model, &iter, 0, &kind, -1);
        duplicate = g_str_equal(kind, "Possible duplicate");
        g_free(kind);
        if (duplicate) break;
    }
    check(duplicate, "Code Review did not display the duplicate pair");
    gtk_tree_selection_select_iter(gtk_tree_view_get_selection(view), &iter);
    auto* buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(childOfType(dialog, GTK_TYPE_TEXT_VIEW)));
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buffer, &start, &end);
    auto* text = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);
    bool both = g_strstr_len(text, -1, "first.cpp:1") && g_strstr_len(text, -1, "second.cpp:1") &&
                g_strstr_len(text, -1, "int area") && g_strstr_len(text, -1, "int copy");
    g_free(text);
    check(both, "Review selection did not preview both source locations");
    gtk_widget_destroy(dialog);
    gtk_widget_destroy(GTK_WIDGET(frame));
    g_object_unref(app);
}

void checkProjectTools(const fs::path& home)
{
    auto root = home / "mixed project";
    fs::create_directories(root / "native");
    fs::create_directories(root / "rust/src");
    fs::create_directories(root / "go");
    std::ofstream(root / "native/CMakeLists.txt") << "cmake_minimum_required(VERSION 3.15)\nproject(example LANGUAGES CXX)\nadd_executable(example main.cpp)\n";
    std::ofstream(root / "Cargo.toml") << "[workspace]\nmembers=['rust']\nresolver='2'\n";
    std::ofstream(root / "rust/Cargo.toml") << "[package]\nname='example'\nversion='0.1.0'\nedition='2021'\n";
    std::ofstream(root / "go/go.mod") << "module example.test/app\n\ngo 1.20\n";
    const auto c = root / "small.c";
    std::ofstream(c) << "int main() {\nreturn missing;\n}\n";
    const auto cpp = root / "native/main.cpp", rust = root / "rust/src/main.rs", go = root / "go/main.go";
    std::ofstream(cpp) << "int main() {\nreturn missing;\n}\n";
    std::ofstream(rust) << "fn main() {\nlet _ = missing;\nlet _: Option<i32> = None; let _ = r\"raw\"; if false { println!(\"{}\", 42); } // note\n}\n";
    std::ofstream(go) << "package main\nfunc main() { _ = missing }\nvar sample = `raw`\nfunc more(v int) { if true { println(42) } } // note\n";
    auto* app = createRevPadApplication();
    g_application_set_flags(G_APPLICATION(app), static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE));
    check(g_application_register(G_APPLICATION(app), nullptr, nullptr), "Could not register build test");
    open(app, root);
    auto* frame = gtk_application_get_active_window(app);
    auto* book = GTK_NOTEBOOK(childOfType(GTK_WIDGET(frame), GTK_TYPE_NOTEBOOK));
    for (const auto& file : {c, cpp, rust, go})
    {
        open(app, file);
        auto sci = editor(book);
        sci.Colourise(0, -1);
        if (file == rust || file == go)
        {
            auto text = sci.StringOfRange({0, sci.Length()});
            auto checkColor = [&](const char* token, int expected) {
                auto pos = text.find(token);
                if (pos == text.npos || sci.StyleGetFore(sci.StyleIndexAt(pos)) != expected)
                    throw std::runtime_error(file.string() + " has incorrect syntax color for " + token);
            };
            check(sci.StyleGetBack(sci.StyleAt(0)) == 0x1F1F1F, "Incorrect Dark Modern background");
            checkColor(file == rust ? "fn" : "package", 0xD69C56);
            checkColor("raw", 0x7891CE);
            checkColor("if", 0xC086C5);
            checkColor("println", 0xAADCDC);
            checkColor("42", 0xA8CEB5);
            checkColor("// note", 0x55996A);
            checkColor(file == go ? "int)" : "Option", 0xB0C94E);
            if (file == go)
            {
                auto pos = text.find("println");
                sci.SetSel(pos, pos + 7);
                g_action_group_activate_action(G_ACTION_GROUP(frame), "copy-formatted", nullptr);
                auto* clipboard = gtk_widget_get_clipboard(GTK_WIDGET(frame), GDK_SELECTION_CLIPBOARD);
                auto* copied = gtk_clipboard_wait_for_text(clipboard);
                check(copied && std::string_view(copied) == "println", "Formatted copy lost the Go built-in");
                g_free(copied);
            }
        }
        else
            check(sci.StyleGetFore(sci.StyleAt(0)) == 0x727BFF, "Incorrect C/C++ keyword color");
        const char* tool = file == c ? "clang" : file == cpp ? "cmake" : file == rust ? "cargo" : "go";
        if (ReviewPlatform::findTool(tool).empty()) continue;
        g_action_group_activate_action(G_ACTION_GROUP(frame), "build-project", nullptr);
        auto* dialog = GTK_WIDGET(g_object_get_data(G_OBJECT(frame), "project-build"));
        check(dialog, "Build action did not open its output");
        auto* view = GTK_TREE_VIEW(childOfType(dialog, GTK_TYPE_TREE_VIEW));
        auto* model = gtk_tree_view_get_model(view);
        GtkTreeIter iter;
        waitFor([&] {
            for (bool valid = gtk_tree_model_get_iter_first(model, &iter); valid; valid = gtk_tree_model_iter_next(model, &iter))
            {
                gchar* location = nullptr;
                gtk_tree_model_get(model, &iter, 2, &location, -1);
                bool match = location && file.string() + ":2" == location;
                g_free(location);
                if (match) return true;
            }
            auto* status = GTK_LABEL(childOfType(dialog, GTK_TYPE_LABEL));
            if (std::string_view(gtk_label_get_text(status)).starts_with("Build failed"))
            {
                for (bool valid = gtk_tree_model_get_iter_first(model, &iter); valid; valid = gtk_tree_model_iter_next(model, &iter))
                {
                    gchar* detail = nullptr;
                    gtk_tree_model_get(model, &iter, 1, &detail, -1);
                    std::cerr << detail << '\n';
                    g_free(detail);
                }
                throw std::runtime_error("No navigable diagnostic for " + file.string());
            }
            return false;
        }, "Build output did not link the expected compiler error", 90);
        gtk_tree_selection_select_iter(gtk_tree_view_get_selection(view), &iter);
        auto* path = gtk_tree_model_get_path(model, &iter);
        gtk_tree_view_row_activated(view, path, gtk_tree_view_get_column(view, 0));
        gtk_tree_path_free(path);
        check(sci.LineFromPosition(sci.CurrentPos()) == 1, "Build diagnostic opened the wrong source line");
        gtk_widget_destroy(dialog);
    }
    gtk_widget_destroy(GTK_WIDGET(frame));
    g_object_unref(app);
    std::atomic_bool stop{false};
    git(root, {"init", "-q"});
    // Keep compiler-generated artifacts out of this workspace review.
    std::ofstream(root / ".gitignore") << "build/\ntarget/\n";
    std::ofstream(rust) << "fn main() {\n let unused_name = 42;\n}\n";
    std::ofstream(go) << "package main\nfunc main() { return; println(42) }\n";
    std::ofstream(c) << "int main(void) {return 0;}\n";
    std::ofstream(cpp) << "int main() {}\n";
    for (const auto& file : {c, cpp, rust, go})
    {
        const char* tool = file == c ? "clang" : file == cpp ? "cmake" : file == rust ? "cargo" : "go";
        if (ReviewPlatform::findTool(tool).empty()) continue;
        check(BuildProject(root, file, stop, [](Finding) {}, [](auto) {}) == L"Build succeeded",
              "A valid fixture project failed to build");
    }
    auto cmake = ReviewPlatform::findTool("cmake");
    if (!cmake.empty())
    {
        // The child's first line must arrive while its subprocess is still running.
        std::ofstream(root / "slow.cmake") << "message(STARTED)\nexecute_process(COMMAND \"${CMAKE_COMMAND}\" -E sleep 15)\n";
        auto start = g_get_monotonic_time();
        try
        {
            ReviewPlatform::run(cmake, {"-P", "slow.cmake"}, root, home / "slow.log", stop, [&](const std::string& line) {
                if (line == "STARTED") stop = true;
            });
        }
        catch (const std::runtime_error&) { if (!stop) throw; }
        check(stop && g_get_monotonic_time() - start < 10 * G_TIME_SPAN_SECOND, "Build output or cancellation was delayed");
        stop = false;
    }
    bool inGit = false, rustFinding = false, goFinding = false;
    Scan(root, {}, stop, inGit, [&](Finding f) {
        if (!f.first.changed || f.first.line != 2) return;
        rustFinding |= f.kind == L"Clippy" && root / f.first.file == rust;
        goFinding |= f.kind == L"Go vet" && root / f.first.file == go;
    }, [](auto) {});
    if (!ReviewPlatform::findTool("cargo-clippy").empty()) check(rustFinding, "Missing changed-line Clippy finding");
    if (!ReviewPlatform::findTool("go").empty()) check(goFinding, "Missing changed-line Go vet finding");
}

void run(const fs::path& home)
{
    auto root = home / "repo";
    fs::create_directories(root / "src");
    auto dictionaryDir = home / "dictionaries";
    fs::create_directories(dictionaryDir);
    std::ofstream(dictionaryDir / "revpad_test.aff") << "SET UTF-8\n";
    std::ofstream(dictionaryDir / "revpad_test.dic") << "2\nanswer\nhello\n";
    auto searchPath = dictionaryDir.string();
    if (auto* existing = g_getenv("DICPATH")) searchPath += G_SEARCHPATH_SEPARATOR_S + std::string(existing);
    g_setenv("DICPATH", searchPath.c_str(), TRUE);
    if (setSpellingLanguage("en_US"))
    {
        auto corrections = spellingSuggestions("mispelled");
        check(std::find(corrections.begin(), corrections.end(), "misspelled") != corrections.end(),
              "The installed English dictionary did not suggest the correction");
    }
    Preferences::get().setSpellLanguage("revpad_test");
    auto snippetDir = fs::path(g_get_user_config_dir()) / "revpad";
    fs::create_directories(snippetDir);
    std::ofstream(snippetDir / "autocomplete.ini") << "\xef\xbb\xbf[c/c++]\r\n; user overrides\r\n"
        "SNIPPET_class=replacement\\n^0^\r\nsnippet_for=\r\nsnippet_custom=hello\r\n"
        "[Python]\r\nsnippet_custom=other\r\n";
    std::ofstream(snippetDir / "shortcuts.ini") << "\xef\xbb\xbf[shortcuts]\r\n"
        "cmdNothing=Alt,VK_F8\r\ncmdLineWrap=Alt,VK_F8\r\ncmdLineWrap=Ctrl,K,J\r\nSCI_LINEDOWN=Alt,MyFunctionKey\r\nSCI_LINEUP=Alt,0x55\r\n[virtkeys]\r\nMYFUNCTIONKEY=0x75\r\n";
    auto snippets = languageSnippets("C/C++");
    auto hasSnippet = [&](const char* key, const char* text) {
        return std::any_of(snippets.begin(), snippets.end(), [&](const Snippet& snippet) {
            return snippet.name == key && snippet.text == text;
        });
    };
    check(hasSnippet("class", "replacement\\n^0^") && hasSnippet("custom", "hello") &&
          std::none_of(snippets.begin(), snippets.end(), [](const Snippet& snippet) { return snippet.name == "for"; }),
          "Windows snippet overrides, additions, or removals were lost");
    fs::remove(snippetDir / "autocomplete.ini");
    auto source = root / "src" / "sample file.cpp";
    std::ofstream(source) << "int answer() { return 1; }\n";
    std::ofstream(root / ".editorconfig") << "root = true\n[*.cpp]\nindent_style = space\nindent_size = 3\ntab_width = 3\n";
    auto previewFile = root / "preview.cpp";
    std::string lines;
    for (int i = 0; i < 160; ++i) lines += "// line " + std::to_string(i) + "\n";
    auto deleted = lines.find("// line 80\n");
    std::ofstream(previewFile) << lines.substr(0, deleted) << "// deleted code\n" << lines.substr(deleted);
    git(root, {"init", "-q"});
    git(root, {"add", "."});
    git(root, {"-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "commit", "-qm", "base"});
    std::ofstream(previewFile) << lines;
    std::ofstream(source) << "int answer() { return 2; }\r\n";
    auto recorder = home / "record arguments.py";
    std::ofstream(recorder) << "import os, pathlib, sys\n"
                               "pathlib.Path('launch-result').write_text('\\n'.join([os.getcwd(), *sys.argv[1:]]))\n";
    auto* scriptArg = g_shell_quote(recorder.c_str());
    LaunchCommands launchers{};
    launchers[7] = {"Record arguments", "python3 " + std::string(scriptArg) +
                    " $(TAB_PATH) $(TAB_DIR) $(TAB_NAME) $(TAB_EXT) $(LINE) $(POS) $(SEL_TEXT) $(SEL_TEXT_ESCAPED)"};
    g_free(scriptArg);
    Preferences::get().setLaunchCommands(launchers);
    auto* app = createRevPadApplication();
    g_application_set_flags(G_APPLICATION(app), static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE));
    check(g_application_register(G_APPLICATION(app), nullptr, nullptr), "Could not register GTK application");
    auto severityLog = root / "messages.log";
    std::ofstream(severityLog) << "ERROR unable to open file\nINFO finished\n";
    open(app, severityLog);
    auto* initialFrame = gtk_application_get_active_window(app);
    auto* initialBook = GTK_NOTEBOOK(childOfType(GTK_WIDGET(initialFrame), GTK_TYPE_NOTEBOOK));
    auto logEditor = editor(initialBook);
    logEditor.Colourise(0, -1);
    check(logEditor.StyleAt(0) == 15 && logEditor.StyleAt(logEditor.PositionFromLine(1)) == 5,
          "The Windows log lexer did not distinguish error and information lines");
    open(app, previewFile);
    auto previewEditor = editor(initialBook);
    auto previewAction = [&](const char* name) { g_action_group_activate_action(G_ACTION_GROUP(initialFrame), name, nullptr); };
    auto checkNavigationKey = [&](const char* key, const char* action) {
        auto** actions = gtk_application_get_actions_for_accel(app, key);
        check(actions && g_strv_length(actions) == 1 && g_str_equal(actions[0], action), "Incorrect Git navigation binding");
        g_strfreev(actions);
    };
    checkNavigationKey("F9", "win.next-change");
    checkNavigationKey("F10", "win.previous-change");
    checkNavigationKey("<Shift>F9", "win.next-changed-file");
    checkNavigationKey("<Shift>F10", "win.previous-changed-file");
    auto pressFunctionKey = [&](guint keyval, guint modifiers = 0) {
        GdkKeymapKey* keys = nullptr;
        gint count = 0;
        auto* keymap = gdk_keymap_get_for_display(gtk_widget_get_display(GTK_WIDGET(initialFrame)));
        check(gdk_keymap_get_entries_for_keyval(keymap, keyval, &keys, &count) && count, "Missing function key");
        GdkEventKey event{};
        event.type = GDK_KEY_PRESS;
        event.window = gtk_widget_get_window(GTK_WIDGET(initialFrame));
        event.keyval = keyval;
        event.state = modifiers;
        event.hardware_keycode = keys[0].keycode;
        event.group = keys[0].group;
        g_free(keys);
        gboolean handled = FALSE;
        g_signal_emit_by_name(initialFrame, "key-press-event", &event, &handled);
        check(handled, "The window did not handle the Git navigation key");
    };
    waitFor([&] { return previewEditor.MarkerGet(80) & (1 << 2); }, "Deletion marker missing");
    pressFunctionKey(GDK_KEY_F9);
    while (g_main_context_iteration(nullptr, FALSE)) {}
    check(previewEditor.CallTipActive(), "F9's own scroll dismissed its deletion preview");
    pressFunctionKey(GDK_KEY_F9);
    check(!previewEditor.CallTipActive(), "F9 left the previous deletion preview open");
    previewEditor.GotoLine(100);
    pressFunctionKey(GDK_KEY_F9);
    check(previewEditor.LineFromPosition(previewEditor.CurrentPos()) == 100, "F9 wrapped past the last change");
    pressFunctionKey(GDK_KEY_F10);
    check(previewEditor.CallTipActive(), "F10 did not open the deletion preview");
    previewAction("copy-name");
    check(!previewEditor.CallTipActive(), "A command left deleted code visible");
    previewEditor.GotoLine(20);
    pressFunctionKey(GDK_KEY_F10);
    check(previewEditor.LineFromPosition(previewEditor.CurrentPos()) == 20, "F10 wrapped before the first change");
    previewAction("next-change");
    check(previewEditor.CallTipActive(), "Next Change did not show deleted code");
    previewEditor.SetFirstVisibleLine(0);
    waitFor([&] { return !previewEditor.CallTipActive(); }, "Scrolling left deleted code visible");
    previewEditor.InsertText(0, "// unsaved edit\n");
    waitFor([&] { return (previewEditor.MarkerGet(0) & 1) && (previewEditor.MarkerGet(81) & (1 << 2)); },
            "Expected both the unsaved addition and the on-disk deletion");
    git(root, {"add", "preview.cpp"});
    git(root, {"-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "commit", "-qm", "external deletion"});
    waitFor([&] { return !(previewEditor.MarkerGet(81) & (1 << 2)) && (previewEditor.MarkerGet(0) & 1); },
            "External commit did not refresh the active editor while retaining the unsaved change", 12);
    check(previewEditor.Modify(), "Refreshing Git markers discarded the unsaved edit");
    previewEditor.Undo();
    previewAction("close");
    open(app, source);
    auto* frame = gtk_application_get_active_window(app);
    auto* book = GTK_NOTEBOOK(childOfType(GTK_WIDGET(frame), GTK_TYPE_NOTEBOOK));
    gtk_notebook_set_current_page(book, 0);
    g_action_group_activate_action(G_ACTION_GROUP(frame), "close", nullptr);
    check(book && gtk_notebook_get_n_pages(book) == 1, "Opening file did not create one tab");
    auto* ribbonToggle = GTK_TOGGLE_BUTTON(childOfType(GTK_WIDGET(frame), GTK_TYPE_CHECK_BUTTON, "ribbon-toggle"));
    auto* ribbon = gtk_widget_get_parent(gtk_widget_get_parent(GTK_WIDGET(ribbonToggle)));
    auto* commands = childOfType(ribbon, GTK_TYPE_STACK);
    auto* tabs = childOfType(ribbon, GTK_TYPE_STACK_SWITCHER);
    g_action_group_activate_action(G_ACTION_GROUP(frame), "toggle-ribbon", nullptr);
    gtk_widget_show_all(ribbon);
    check(!gtk_widget_get_visible(tabs) && !gtk_widget_get_visible(commands) && gtk_widget_get_visible(GTK_WIDGET(ribbonToggle)) &&
          !Preferences::get().flag("show-ribbon", true), "Collapsed ribbon did not retain only its toggle");
    auto* ribbonHeader = gtk_widget_get_parent(GTK_WIDGET(ribbonToggle));
    auto* buttons = gtk_container_get_children(GTK_CONTAINER(ribbonHeader));
    auto* config = GTK_BUTTON(g_list_nth_data(buttons, 2));
    check(config && gtk_widget_get_visible(GTK_WIDGET(config)) &&
          g_strcmp0(gtk_button_get_label(config), "Preferences") == 0 &&
          g_strcmp0(gtk_actionable_get_action_name(GTK_ACTIONABLE(config)), "win.configuration") == 0,
          "Preferences must be the third control on the collapsed ribbon");
    g_list_free(buttons);
    g_idle_add(+[](gpointer data) -> gboolean {
        auto* frame = GTK_WINDOW(data);
        auto* dialogs = gtk_window_list_toplevels();
        for (auto* item = dialogs; item; item = item->next)
        {
            if (!GTK_IS_DIALOG(item->data) || gtk_window_get_transient_for(GTK_WINDOW(item->data)) != frame) continue;
            auto* dialog = GTK_WIDGET(item->data);
            auto* filter = GTK_ENTRY(childOfType(dialog, GTK_TYPE_SEARCH_ENTRY));
            auto* list = GTK_LIST_BOX(childOfType(dialog, GTK_TYPE_LIST_BOX));
            gtk_entry_set_text(filter, "line numbers");
            auto* row = gtk_list_box_get_selected_row(list);
            auto* toggle = GTK_TOGGLE_BUTTON(gtk_bin_get_child(GTK_BIN(row)));
            check(g_str_equal(gtk_actionable_get_action_name(GTK_ACTIONABLE(toggle)), "win.line-numbers") &&
                  gtk_toggle_button_get_active(toggle), "Filter selected the wrong configuration setting");
            g_signal_emit_by_name(filter, "activate");
            check(!Preferences::get().flag("line-numbers", true) && !gtk_toggle_button_get_active(toggle),
                  "Preferences did not update and persist the filtered setting");
            gtk_entry_set_text(filter, "no matching option");
            g_signal_emit_by_name(filter, "activate");
            check(!Preferences::get().flag("line-numbers", true), "Empty search toggled a hidden setting");
            gtk_entry_set_text(filter, "line numbers");
            gtk_button_clicked(GTK_BUTTON(toggle));
            gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_CLOSE);
            break;
        }
        g_list_free(dialogs);
        return G_SOURCE_REMOVE;
    }, frame);
    gtk_button_clicked(config);
    check(Preferences::get().flag("line-numbers", false), "Clicking the configuration checkbox did not restore the setting");
    gtk_toggle_button_set_active(ribbonToggle, TRUE);
    check(gtk_widget_get_visible(tabs) && gtk_widget_get_visible(commands), "Ribbon did not expand again");
    auto sci = editor(book);
    auto action = [&](const char* command) { g_action_group_activate_action(G_ACTION_GROUP(frame), command, nullptr); };
    check(sci.EOLMode() == Scintilla::EndOfLine::CrLf && sci.TabWidth() == 3 && sci.Indent() == 3, "Formatting was not detected");
    check(sci.StyleAt(0) == 5 && sci.MarginWidthN(0) > 0, "C++ syntax or line numbers missing");
    auto chooseOption = [&](const char* command, const char* option) {
        g_idle_add([](gpointer data) -> gboolean {
            auto* windows = gtk_window_list_toplevels();
            for (auto* item = windows; item; item = item->next)
            {
                if (!GTK_IS_DIALOG(item->data) || !gtk_widget_get_visible(GTK_WIDGET(item->data)))
                    continue;
                auto* search = GTK_ENTRY(childOfType(GTK_WIDGET(item->data), GTK_TYPE_SEARCH_ENTRY));
                if (search)
                    gtk_entry_set_text(search, static_cast<const char*>(data));
                gtk_dialog_response(GTK_DIALOG(item->data), GTK_RESPONSE_ACCEPT);
            }
            g_list_free(windows);
            return G_SOURCE_REMOVE;
        }, const_cast<char*>(option));
        action(command);
    };
    auto snippetPath = snippetDir / "autocomplete.ini";
    std::ofstream(snippetPath) << "; previous settings\r\n[Python]\r\nsnippet_keep=unchanged\r\n";
    g_idle_add([](gpointer) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next)
        {
            if (!GTK_IS_DIALOG(item->data) || g_strcmp0(gtk_window_get_title(GTK_WINDOW(item->data)), "Code Snippets")) continue;
            auto* dialog = GTK_WIDGET(item->data);
            auto* name = GTK_ENTRY(childOfType(dialog, GTK_TYPE_ENTRY));
            auto* text = GTK_TEXT_VIEW(childOfType(dialog, GTK_TYPE_TEXT_VIEW));
            gtk_entry_set_text(name, "revpad_test");
            gtk_text_buffer_set_text(gtk_text_view_get_buffer(text), "first\n\t^0^", -1);
            gtk_dialog_response(GTK_DIALOG(dialog), 2);
            g_idle_add([](gpointer data) -> gboolean {
                gtk_dialog_response(GTK_DIALOG(data), GTK_RESPONSE_CLOSE);
                return G_SOURCE_REMOVE;
            }, dialog);
        }
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }, nullptr);
    action("configure-snippets");
    auto savedSnippets = languageSnippets("C/C++");
    check(std::any_of(savedSnippets.begin(), savedSnippets.end(), [](const Snippet& entry) {
        return entry.name == "revpad_test" && entry.text == "first\\n\\t^0^";
    }), "The snippet configuration dialog did not save multiline text for the active language");
    std::ifstream snippetFile(snippetPath, std::ios::binary);
    std::string snippetBytes(std::istreambuf_iterator<char>(snippetFile), {});
    check(snippetBytes.starts_with("; previous settings\r\n[Python]\r\nsnippet_keep=unchanged\r\n"), "Editing snippets changed another section");
    action("spell-check");
    sci.SetText("badword // hello wrongword ACRONYM id123");
    sci.Colourise(0, -1);
    waitFor([&] { return sci.IndicatorValueAt(spellingIndicator, 17) != 0; }, "Spell checker did not mark a misspelling");
    check(!sci.IndicatorValueAt(spellingIndicator, 12) && !sci.IndicatorValueAt(spellingIndicator, 38), "Spelling marked a dictionary word or numbered identifier");
    action("spell-comments");
    check(!sci.IndicatorValueAt(spellingIndicator, 0) && sci.IndicatorValueAt(spellingIndicator, 17), "Comment-only spelling included code or skipped comments");
    action("spell-uppercase");
    check(!sci.IndicatorValueAt(spellingIndicator, 28), "Uppercase spelling setting ignored");
    sci.GotoPos(17);
    chooseOption("spell-correct", "Add to Dictionary");
    check(!sci.IndicatorValueAt(spellingIndicator, 17), "Added word is still underlined");
    check(fs::exists(fs::path(g_get_user_data_dir()) / "revpad/spelling/revpad_test.txt"), "Personal dictionary was not saved");
    action("spell-check");
    check(!sci.IndicatorValueAt(spellingIndicator, 17), "Disabling spelling left an underline");
    action("spell-comments");
    action("spell-uppercase");
    sci.Undo();
    action("regex-capture");
    auto* capture = gtk_window_list_toplevels();
    GtkWidget* captureDialog = nullptr;
    for (auto* item = capture; item; item = item->next)
        if (GTK_IS_DIALOG(item->data) && g_strcmp0(gtk_window_get_title(GTK_WINDOW(item->data)), "Capture Regex") == 0)
            captureDialog = GTK_WIDGET(item->data);
    g_list_free(capture);
    check(captureDialog, "Capture Regex dialog did not open");
    auto* captureQuery = GTK_ENTRY(childOfType(captureDialog, GTK_TYPE_ENTRY, "patterns"));
    auto* captureFormat = GTK_ENTRY(childOfType(captureDialog, GTK_TYPE_ENTRY, "formats"));
    gtk_entry_set_text(captureQuery, "(int) (answer)");
    gtk_entry_set_text(captureFormat, "$2=$1 $$");
    gtk_dialog_response(GTK_DIALOG(captureDialog), GTK_RESPONSE_APPLY);
    auto* captureOutput = SCINTILLA_OBJECT(childOfType(captureDialog, SCINTILLA_TYPE_OBJECT));
    char captured[64]{};
    scintilla_object_send_message(captureOutput, SCI_GETTEXT, sizeof(captured), reinterpret_cast<sptr_t>(captured));
    check(g_str_equal(captured, "answer=int $") && sci.IndicatorValueAt(20, 4) &&
          sci.IndicGetStrokeWidth(20) == 300 &&
          Preferences::get().history("regex-capture", "patterns").front() == "(int) (answer)", "Capture formatting, highlighting or history failed");
    gtk_entry_set_text(captureQuery, "(?:)");
    gtk_dialog_response(GTK_DIALOG(captureDialog), GTK_RESPONSE_APPLY);
    check(scintilla_object_send_message(captureOutput, SCI_GETLENGTH, 0, 0) == 0,
          "Capture Regex emitted an empty match");
    gtk_entry_set_text(captureQuery, "(");
    gtk_dialog_response(GTK_DIALOG(captureDialog), GTK_RESPONSE_APPLY);
    gtk_entry_set_text(captureQuery, "(answer)");
    gtk_entry_set_text(captureFormat, "$1\\x21\\0");
    gtk_dialog_response(GTK_DIALOG(captureDialog), GTK_RESPONSE_APPLY);
    check(scintilla_object_send_message(captureOutput, SCI_GETLENGTH, 0, 0) == 8 &&
          scintilla_object_send_message(captureOutput, SCI_GETCHARAT, 6, 0) == '!' &&
          scintilla_object_send_message(captureOutput, SCI_GETCHARAT, 7, 0) == 0,
          "Capture Regex lost numeric escapes or failed to recover from an invalid pattern");
    gtk_dialog_response(GTK_DIALOG(captureDialog), GTK_RESPONSE_CLOSE);
    check(!sci.IndicatorValueAt(20, 4), "Closing Capture Regex left highlights behind");
    sci.GotoPos(1);
    action("uppercase");
    check(sci.StringOfRange({sci.SelectionStart(), sci.SelectionEnd()}).starts_with("INT"), "Uppercase with a caret did not convert the current line");
    action("lowercase");
    check(sci.StringOfRange({sci.SelectionStart(), sci.SelectionEnd()}).starts_with("int"), "Lowercase did not convert the selected line");
    sci.Undo();
    sci.Undo();
    sci.GotoPos(0);
    g_idle_add([](gpointer frame) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next)
        {
            if (!GTK_IS_DIALOG(item->data) || gtk_window_get_transient_for(GTK_WINDOW(item->data)) != frame)
                continue;
            auto* dialog = GTK_DIALOG(item->data);
            auto* grid = GTK_GRID(childOfType(gtk_dialog_get_content_area(dialog), GTK_TYPE_GRID));
            gtk_combo_box_set_active(GTK_COMBO_BOX(gtk_grid_get_child_at(grid, 1, 0)), 1); // UTF-8 BOM
            gtk_combo_box_set_active(GTK_COMBO_BOX(gtk_grid_get_child_at(grid, 1, 1)), 2); // CR
            gtk_dialog_response(dialog, GTK_RESPONSE_ACCEPT);
        }
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }, frame);
    action("new-defaults");
    check(sci.EOLMode() == Scintilla::EndOfLine::CrLf, "New document defaults changed an existing document");
    action("new");
    check(editor(book).EOLMode() == Scintilla::EndOfLine::Cr &&
          Preferences::get().number("new-encoding", -1) == static_cast<int>(Encoding::Utf8Bom),
          "New document format defaults were not applied");
    Preferences::get().setNumber("new-eol", static_cast<int>(Scintilla::EndOfLine::Lf));
    Preferences::get().setNumber("new-encoding", static_cast<int>(Encoding::Utf8));
    std::string firstUntitled = gtk_window_get_title(frame);
    action("new");
    check(firstUntitled.starts_with("Untitled ") && firstUntitled != gtk_window_get_title(frame),
          "New documents did not receive distinct tab names");
    action("close");
    action("close");
    auto group = home / "chooser";
    fs::create_directory(group);
    std::ofstream(group / "first.txt") << "first";
    std::ofstream(group / "second.txt") << "second";
    open(app, group / "first.txt");
    struct ChooserCheck { fs::path directory; bool ready = false; int attempts = 0; } chooserCheck{group};
    g_timeout_add(50, [](gpointer data) -> gboolean {
        auto& state = *static_cast<ChooserCheck*>(data);
        auto* windows = gtk_window_list_toplevels();
        bool done = false;
        for (auto* item = windows; item; item = item->next)
        {
            if (!GTK_IS_FILE_CHOOSER_DIALOG(item->data) || !gtk_widget_get_visible(GTK_WIDGET(item->data)))
                continue;
            auto* chooser = GTK_FILE_CHOOSER(item->data);
            auto* folder = gtk_file_chooser_get_current_folder(chooser);
            gtk_file_chooser_select_all(chooser);
            auto* files = gtk_file_chooser_get_files(chooser);
            state.ready = folder && state.directory == folder && gtk_file_chooser_get_select_multiple(chooser) &&
                          g_slist_length(files) == 2;
            g_slist_free_full(files, g_object_unref);
            g_free(folder);
            if (state.ready || ++state.attempts >= 80)
            {
                gtk_dialog_response(GTK_DIALOG(chooser), state.ready ? GTK_RESPONSE_ACCEPT : GTK_RESPONSE_CANCEL);
                done = true;
            }
        }
        g_list_free(windows);
        return done ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
    }, &chooserCheck);
    action("open");
    check(chooserCheck.ready && gtk_notebook_get_n_pages(book) == 3,
          "Open did not select files in the document directory or duplicated an existing tab");
    auto* recentFolder = g_file_new_for_path(group.c_str());
    Preferences::get().remember("folders", recentFolder);
    g_object_unref(recentFolder);
    struct RecentCheck { int step = 0; std::string uri; bool verified = false; } recentCheck;
    g_idle_add([](gpointer data) -> gboolean {
        auto& state = *static_cast<RecentCheck*>(data);
        auto* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next)
        {
            if (!GTK_IS_DIALOG(item->data) || !gtk_widget_get_visible(GTK_WIDGET(item->data))) continue;
            auto* dialog = GTK_DIALOG(item->data);
            auto& prefs = Preferences::get();
            if (state.step == 0)
            {
                auto* list = GTK_LIST_BOX(childOfType(GTK_WIDGET(dialog), GTK_TYPE_LIST_BOX));
                auto entries = prefs.recentItems();
                size_t firstFile = 0;
                while (entries.at(firstFile).folder) ++firstFile;
                auto heading = [&](size_t i) {
                    auto* row = gtk_list_box_get_row_at_index(list, i);
                    auto* header = gtk_list_box_row_get_header(row);
                    auto* divider = childOfType(header, GTK_TYPE_SEPARATOR);
                    check(divider && gtk_widget_get_mapped(divider), "Recent group divider is missing");
                    return gtk_label_get_text(GTK_LABEL(childOfType(header, GTK_TYPE_LABEL)));
                };
                state.verified = firstFile > 0 && g_str_equal(heading(0), "Folders") && g_str_equal(heading(firstFile), "Files");
                state.uri = entries.at(firstFile + 1).path;
                gtk_list_box_select_row(list, gtk_list_box_get_row_at_index(list, firstFile + 1));
                gtk_dialog_response(dialog, 1);
            }
            else if (state.step == 1)
            {
                auto entries = prefs.recentItems();
                auto firstFile = std::find_if(entries.begin(), entries.end(), [](const auto& entry) { return !entry.folder; });
                state.verified &= firstFile != entries.end() && firstFile->path == state.uri && firstFile->pinned;
                gtk_dialog_response(dialog, 3);
            }
            else if (state.step == 2)
            {
                auto entries = prefs.recentItems();
                auto* file = g_file_new_for_uri(state.uri.c_str());
                state.verified &= !entries.empty() && std::none_of(entries.begin(), entries.end(), [&](const auto& entry) { return entry.path == state.uri; }) &&
                                  !prefs.pinned("files", state.uri) && g_file_query_exists(file, nullptr);
                g_object_unref(file);
                gtk_dialog_response(dialog, 2);
            }
            else
            {
                state.verified &= prefs.recentItems().empty() && !prefs.pinned("files", state.uri);
                gtk_dialog_response(dialog, GTK_RESPONSE_CANCEL);
            }
            ++state.step;
            break;
        }
        g_list_free(windows);
        return state.step < 4 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
    }, &recentCheck);
    action("recent-files");
    check(recentCheck.verified, "Recent Files failed to pin, reorder, or clear its history");
    open(app, group / "first.txt");
    editor(book).AppendText(1, "!");
    open(app, group / "second.txt");
    editor(book).AppendText(1, "!");
    auto originalPage = gtk_notebook_get_current_page(book);
    check(g_action_group_get_action_enabled(G_ACTION_GROUP(frame), "save-all"), "Save All missed modified tabs");
    auto** saveAllKeys = gtk_application_get_accels_for_action(app, "win.save-all");
    guint key;
    GdkModifierType modifiers;
    gtk_accelerator_parse(saveAllKeys[0], &key, &modifiers);
#ifdef __APPLE__
    constexpr auto primary = GDK_META_MASK;
#else
    constexpr auto primary = GDK_CONTROL_MASK;
#endif
    check(key == GDK_KEY_s && modifiers == (primary | GDK_SHIFT_MASK), "Primary+Shift+S was not assigned to Save All");
    g_strfreev(saveAllKeys);
    action("save-all");
    std::string firstSaved, secondSaved;
    std::ifstream(group / "first.txt") >> firstSaved;
    std::ifstream(group / "second.txt") >> secondSaved;
    check(firstSaved == "first!" && secondSaved == "second!" && gtk_notebook_get_current_page(book) == originalPage &&
          !g_action_group_get_action_enabled(G_ACTION_GROUP(frame), "save-all"), "Save All missed files or changed the active tab");
    open(app, group / "second.txt");
    open(app, source);
    auto switchKey = [&](const char* signal, guint symbol, guint modifiers) {
        GdkEventKey key{};
        key.type = g_str_equal(signal, "key-press-event") ? GDK_KEY_PRESS : GDK_KEY_RELEASE;
        key.window = gtk_widget_get_window(GTK_WIDGET(frame));
        key.keyval = symbol;
        key.state = modifiers;
        gboolean handled = FALSE;
        g_signal_emit_by_name(frame, signal, &key, &handled);
        check(handled, "Tab switcher did not handle its keyboard event");
    };
    auto* sourceEditor = childOfType(gtk_notebook_get_nth_page(book, gtk_notebook_get_current_page(book)), SCINTILLA_TYPE_OBJECT);
    auto typeBrace = [&](guint symbol) {
        GdkEventKey event{};
        event.type = GDK_KEY_PRESS;
        event.window = gtk_widget_get_window(sourceEditor);
        event.keyval = symbol;
        gboolean handled = FALSE;
        g_signal_emit_by_name(sourceEditor, "key-press-event", &event, &handled);
        check(handled, "The editor did not consume the automatic brace");
    };
    sci.SetSel(4, 10);
    typeBrace(GDK_KEY_parenleft);
    check(sci.StringOfRange({4, 12}) == "(answer)" && sci.CurrentPos() == 5,
          "Parentheses did not wrap the selected identifier");
    sci.Undo();
    sci.SetEmptySelection(0);
    typeBrace(GDK_KEY_braceleft);
    check(sci.StringOfRange({0, 2}) == "{}" && sci.CurrentPos() == 1, "Curly braces did not leave the caret between the pair");
    sci.Undo();
    sci.SetSel(0, 10);
    action("launch-7");
    auto result = source.parent_path() / "launch-result";
    auto expected = source.parent_path().string() + "\n" + source.string() + "\n" + source.parent_path().string() +
                    "\nsample file\ncpp\n0\n10\nint answer\nint%20answer";
    waitFor([&] {
        std::ifstream input(result);
        return std::string(std::istreambuf_iterator<char>(input), {}) == expected;
    }, "Custom command failed to preserve argument boundaries, editor context, or working directory");
    sci.SetEmptySelection(0);
    switchKey("key-press-event", GDK_KEY_F6, GDK_MOD1_MASK);
    check(sci.LineFromPosition(sci.CurrentPos()) == 1, "Scintilla keyboard command did not move the caret");
    switchKey("key-press-event", GDK_KEY_u, GDK_MOD1_MASK);
    check(sci.LineFromPosition(sci.CurrentPos()) == 0, "Hexadecimal character shortcut did not move the caret");
    sci.SetEmptySelection(0);
    auto previousWrap = sci.WrapMode();
    switchKey("key-press-event", GDK_KEY_F8, GDK_MOD1_MASK);
    check(sci.WrapMode() != previousWrap, "Later user shortcut did not override the earlier binding");
    switchKey("key-press-event", GDK_KEY_k, GDK_CONTROL_MASK);
    switchKey("key-press-event", GDK_KEY_j, GDK_CONTROL_MASK);
    check(sci.WrapMode() == previousWrap, "User-defined chord did not dispatch the configured command");
    switchKey("key-press-event", GDK_KEY_e, GDK_CONTROL_MASK);
    switchKey("key-press-event", GDK_KEY_w, GDK_CONTROL_MASK);
    check(sci.WrapMode() != previousWrap && gtk_notebook_get_n_pages(book) == 3,
          "Ctrl+E, Ctrl+W closed the tab or failed to toggle wrapping");
    action("wrap");
    switchKey("key-press-event", GDK_KEY_k, GDK_CONTROL_MASK);
    switchKey("key-press-event", GDK_KEY_k, GDK_CONTROL_MASK);
    check(sci.MarkerGet(0) & (1 << 4), "Ctrl+K, Ctrl+K did not toggle a bookmark");
    action("bookmark");
    switchKey("key-press-event", GDK_KEY_Tab, GDK_CONTROL_MASK);
    check(gtk_notebook_get_current_page(book) == 0, "Tab switcher activated before Control was released");
    switchKey("key-release-event", GDK_KEY_Control_L, GDK_CONTROL_MASK);
    check(editor(book).StringOfRange({0, 6}) == "second", "Ctrl+Tab did not return to the most recently viewed document");
    switchKey("key-press-event", GDK_KEY_Tab, GDK_CONTROL_MASK);
    switchKey("key-press-event", GDK_KEY_Escape, GDK_CONTROL_MASK);
    check(editor(book).StringOfRange({0, 6}) == "second", "Escape did not cancel tab switching");
    open(app, source);
    action("close-others");
    sci.InsertText(0, "   {\n      x\n   }\n");
    sci.GotoPos(4);
    waitFor([&] { return sci.HighlightGuide() == 3; }, "Matching braces did not highlight the indentation column");
    action("indentation-guides");
    check(sci.IndentationGuides() == Scintilla::IndentView::None && sci.HighlightGuide() == 0,
          "Hiding indentation guides left the bracket guide active");
    sci.Undo();
    sci.InsertText(0, "// unsaved\r\n");
    sci.SetSel(6, 2);
    action("new-copy");
    auto clone = editor(book);
    check(clone.Length() == sci.Length() && clone.StringOfRange({0, 10}) == "// unsaved" &&
          clone.Anchor() == 6 && clone.CurrentPos() == 2 && clone.TabWidth() == sci.TabWidth() &&
          clone.EOLMode() == sci.EOLMode() && !clone.CanUndo(), "New Copy lost unsaved content, format, or selection");
    clone.InsertText(0, "independent");
    check(sci.CharAt(0) == '/', "Editing the copy changed its source");
    g_idle_add([](gpointer) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next)
            if (GTK_IS_DIALOG(item->data) && gtk_widget_get_visible(GTK_WIDGET(item->data)))
                gtk_dialog_response(GTK_DIALOG(item->data), GTK_RESPONSE_NO);
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }, nullptr);
    action("close");
    sci.Undo();
    sci.InsertText(0, "int <x>\n");
    sci.Colourise(0, -1);
    sci.SetSel(0, 3);
    sci.AddSelection(6, 4);
    action("cut-formatted");
    auto* systemClipboard = gtk_widget_get_clipboard(GTK_WIDGET(frame), GDK_SELECTION_CLIPBOARD);
    auto* plain = gtk_clipboard_wait_for_text(systemClipboard);
    check(plain && std::string_view(plain) == "int\n<x", "Formatted cut lost a selection in plain text");
    g_free(plain);
#ifdef __APPLE__
    const auto htmlTarget = gdk_atom_intern_static_string("public.html");
#else
    const auto htmlTarget = gdk_atom_intern_static_string("text/html");
#endif
    auto* rich = gtk_clipboard_wait_for_contents(systemClipboard, htmlTarget);
    check(rich && gtk_selection_data_get_length(rich) > 0, "Formatted cut did not offer HTML");
    std::string html(reinterpret_cast<const char*>(gtk_selection_data_get_data(rich)), gtk_selection_data_get_length(rich));
    gtk_selection_data_free(rich);
    check(html.find("color:#") != html.npos && html.find("&lt;") != html.npos, "HTML lost styling or markup escaping");
    sci.Undo();
    check(sci.StringOfRange({0, 8}) == "int <x>\n", "Formatted cut could not be undone as a single edit");
    sci.SetEmptySelection(0);
    action("copy");
    plain = gtk_clipboard_wait_for_text(systemClipboard);
    check(plain && std::string_view(plain).starts_with("int <x>"), "Copy with an empty selection missed the current line");
    g_free(plain);
    sci.Undo();
    sci.InsertText(0, "([abc])");
    sci.GotoPos(1);
    action("brace");
    check(sci.CurrentPos() == 6, "Brace jump ignored the bracket before the caret");
    sci.GotoPos(7);
    action("select-braces");
    check(sci.Anchor() == 7 && sci.CurrentPos() == 0, "Reverse brace selection omitted a delimiter");
    sci.GotoPos(2);
    action("select-braces");
    check(sci.Anchor() == 1 && sci.CurrentPos() == 6, "Forward brace selection omitted a delimiter");
    sci.Undo();
    sci.InsertText(0, "cat scatter CAT cat\n");
    sci.SetSel(0, 3);
    waitFor([&] { return sci.IndicatorValueAt(13, 5) != 0; }, "Visible selection occurrence was not highlighted");
    check(!sci.IndicatorValueAt(13, 0) && !sci.IndicatorValueAt(13, 12),
          "Selection highlight included its origin or a different case");
    sci.SetEmptySelection(1);
    waitFor([&] { return !sci.IndicatorValueAt(13, 5); }, "Collapsing the selection left stale highlights");
    action("multi-edit");
    check(sci.Selections() == 2 && sci.SelectionStart() == 0 && sci.SelectionEnd() == 3,
          "Multi-edit included part of a word or lost the primary selection");
    sci.SetSel(1, 3);
    action("multi-edit");
    check(sci.Selections() == 3, "Multi-edit did not match an explicitly selected word fragment");
    sci.SetSel(0, 20);
    action("multi-edit");
    check(sci.Selections() == 1, "Multi-edit expanded a multiline selection");
    sci.Undo();
    sci.InsertText(0, "One one TWO");
    sci.SetSel(0, 3);
    action("mark-1");
    sci.SetSel(8, 11);
    action("mark-2");
    check(sci.IndicatorValueAt(9, 4) && sci.IndicatorValueAt(10, 8), "Independent case-insensitive marks failed");
    sci.InsertText(0, "two ");
    waitFor([&] { return sci.IndicatorValueAt(10, 0) != 0; }, "Newly typed match was not marked");
    sci.SetEmptySelection(0);
    action("mark-1");
    check(!sci.IndicatorValueAt(9, 4) && sci.IndicatorValueAt(10, 0), "Clearing one style changed another");
    action("clear-marks");
    check(!sci.IndicatorValueAt(10, 0), "Clear All Styles left a mark");
    sci.Undo();
    sci.Undo();
    std::ofstream(source.parent_path() / "with space.h") << "// header";
    sci.InsertText(0, "#include \"with space.h\"\n");
    sci.GotoPos(14);
    auto* editorWidget = childOfType(gtk_notebook_get_nth_page(book, 0), SCINTILLA_TYPE_OBJECT);
    gboolean handled = FALSE;
    g_signal_emit_by_name(editorWidget, "popup-menu", &handled);
    auto* menus = gtk_menu_get_for_attach_widget(editorWidget);
    check(handled && menus, "Editor context menu did not open from the keyboard");
    auto* menu = GTK_MENU(menus->data);
    auto* items = gtk_container_get_children(GTK_CONTAINER(menu));
    GtkWidget* pathItem = nullptr;
    GtkWidget* deleteItem = nullptr;
    for (auto* entry = items; entry; entry = entry->next)
        if (g_strcmp0(gtk_menu_item_get_label(GTK_MENU_ITEM(entry->data)), "Open Path at Cursor") == 0)
            pathItem = GTK_WIDGET(entry->data);
        else if (g_strcmp0(gtk_menu_item_get_label(GTK_MENU_ITEM(entry->data)), "Delete") == 0)
            deleteItem = GTK_WIDGET(entry->data);
    g_list_free(items);
    check(deleteItem && gtk_widget_is_sensitive(deleteItem), "Delete was disabled at an empty selection");
    check(pathItem && gtk_widget_is_sensitive(pathItem), "Editor menu is missing its open-path action");
    gtk_menu_shell_activate_item(GTK_MENU_SHELL(menu), pathItem, TRUE);
    check(gtk_notebook_get_n_pages(book) == 2 && editor(book).Length() == 9,
          "Opening quoted relative path did not open the header");
    action("close");
    sci.Undo();
    g_idle_add([](gpointer) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next)
        {
            if (!GTK_IS_DIALOG(item->data) || !gtk_widget_get_visible(GTK_WIDGET(item->data)))
                continue;
            auto* spin = GTK_SPIN_BUTTON(childOfType(GTK_WIDGET(item->data), GTK_TYPE_SPIN_BUTTON));
            if (spin)
                gtk_spin_button_set_value(spin, 88);
            gtk_dialog_response(GTK_DIALOG(item->data), GTK_RESPONSE_ACCEPT);
        }
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }, nullptr);
    action("right-margin");
    check(sci.EdgeColumn() == 88 && sci.EdgeMode() == Scintilla::EdgeVisualStyle::Line,
          "Right Margin did not apply the requested column");
    auto typed = [&](char ch = 't') {
        auto* page = gtk_notebook_get_nth_page(book, gtk_notebook_get_current_page(book));
        auto* widget = childOfType(page, SCINTILLA_TYPE_OBJECT);
        SCNotification notice{};
        notice.nmhdr.code = SCN_CHARADDED;
        notice.ch = ch;
        g_signal_emit_by_name(widget, SCINTILLA_NOTIFY, 0, &notice);
    };
    sci.GotoPos(0);
    sci.BeginUndoAction();
    sci.GotoPos(sci.Length());
    sci.AddText(1, "\n");
    auto pathOffset = sci.CurrentPos();
    auto pathDir = home / "path completion";
    fs::create_directories(pathDir);
    std::ofstream(pathDir / "my document.txt") << "sample";
    auto pathPrefix = std::string("open \"") + pathDir.string() + "/my d";
    sci.AddText(pathPrefix.size(), pathPrefix.data());
    typed('d');
    check(sci.AutoCActive(), "Typing a quoted file path did not list matching names");
    sci.AutoCComplete();
    check(sci.StringOfRange({pathOffset, sci.CurrentPos()}) == pathPrefix + "ocument.txt",
          "Path completion did not preserve the directory or the spaces in the filename");
    sci.EndUndoAction();
    sci.Undo();
    sci.GotoPos(0);
    sci.BeginUndoAction();
    sci.AddText(6, "2*5+5=");
    typed('=');
    check(sci.AutoCActive(), "Typing an arithmetic expression did not offer a result");
    sci.AutoCSelect("0xF");
    sci.AutoCComplete();
    check(sci.StringOfRange({0, 9}) == "2*5+5=0xF", "Hexadecimal result did not preserve the expression");
    sci.EndUndoAction();
    sci.Undo();
    sci.GotoPos(0);
    sci.AddText(3, "ret");
    typed();
    check(sci.AutoCActive(), "Typing a keyword prefix did not offer completion");
    action("automatic-completion");
    typed();
    check(!sci.AutoCActive(), "Disabled automatic completion still opened suggestions");
    action("completion");
    check(sci.AutoCActive(), "Explicit completion did not work with automatic suggestions disabled");
    sci.AutoCCancel();
    sci.Undo();
    sci.GotoPos(0);
    sci.AddText(3, "for");
    action("completion");
    sci.AutoCSelect("for:");
    sci.AutoCComplete();
    check(sci.StringOfRange({0, 5}) == "for (" &&
          sci.StringOfRange({sci.SelectionStart(), sci.SelectionEnd()}) == "size_t",
          "Accepting a snippet completion did not replace the prefix and select the first placeholder");
    sci.Undo();
    sci.Undo();
    action("read-only");
    auto initialLength = sci.Length();
    sci.InsertText(0, "locked");
    check(sci.ReadOnly() && sci.Length() == initialLength &&
          !g_action_group_get_action_enabled(G_ACTION_GROUP(frame), "replace-all"), "Read-only tab accepted edits");
    action("reload");
    check(sci.ReadOnly() && sci.Length() == initialLength && sci.CharAt(0) == 'i',
          "Reload lost contents or protection on a read-only tab");
    action("read-only");
    action("wrap-indent");
    check(sci.WrapIndentMode() == Scintilla::WrapIndentMode::Indent && !sci.Modify(),
          "Indent Wrapped Lines changed the document or failed to apply");
    action("line-numbers");
    check(sci.MarginWidthN(0) == 0, "Line Numbers did not hide the gutter");
    auto* typingMode = childOfType(gtk_notebook_get_nth_page(book, 0), GTK_TYPE_LABEL, "document-status");
    auto* statusBox = gtk_widget_get_parent(gtk_widget_get_parent(typingMode));
    auto* statusButtons = gtk_container_get_children(GTK_CONTAINER(statusBox));
    GtkButton* modeButton = nullptr;
    for (auto* entry = statusButtons; entry; entry = entry->next)
        if (GTK_IS_ACTIONABLE(entry->data) &&
            g_strcmp0(gtk_actionable_get_action_name(GTK_ACTIONABLE(entry->data)), "win.toggle-overtype") == 0)
            modeButton = GTK_BUTTON(entry->data);
    g_list_free(statusButtons);
    check(modeButton && g_str_equal(gtk_button_get_label(modeButton), "INS"), "Status bar did not expose insert mode");
    gtk_button_clicked(modeButton);
    check(sci.Overtype() && g_str_equal(gtk_button_get_label(modeButton), "OVR"), "Clicking typing mode failed");
    gtk_button_clicked(modeButton);
    action("zoom-in");
    check(sci.MarginWidthN(0) == 0, "Zoom restored hidden line numbers");
    auto* zoom = GTK_BUTTON(childOfType(gtk_notebook_get_nth_page(book, 0), GTK_TYPE_MENU_BUTTON, "document-zoom"));
    check(zoom && !g_str_equal(gtk_button_get_label(zoom), "100%"), "Zoom status did not follow keyboard zoom");
    g_action_group_activate_action(G_ACTION_GROUP(frame), "select-zoom", g_variant_new_int32(200));
    check(g_str_equal(gtk_button_get_label(zoom), "200%"), "Status zoom preset did not double the font size");
    action("zoom-reset");
    check(g_str_equal(gtk_button_get_label(zoom), "100%"), "Actual Size did not restore the zoom indicator");
    action("line-numbers");
    check(sci.MarginWidthN(0) > 0, "Line Numbers did not restore the gutter");
    waitFor([&] { return sci.MarkerGet(0) & 2; }, "Git modification marker missing");
    action("bookmark");
    action("show-git-changes");
    check(sci.MarginWidthN(1) == 0 && !(sci.MarkerGet(0) & 2) && (sci.MarkerGet(0) & (1 << 4)) &&
          !g_action_group_get_action_enabled(G_ACTION_GROUP(frame), "next-change"),
          "Hiding Git changes left change markers or removed a bookmark");
    action("show-git-changes");
    waitFor([&] { return sci.MarkerGet(0) & 2; }, "Showing Git changes did not refresh the baseline");
    action("bookmark");
    sci.GotoPos(0);
    sci.AddText(6, "// a\r\n");
    waitFor([&] { return sci.MarkerGet(0) != 0 && g_action_group_get_action_enabled(G_ACTION_GROUP(frame), "undo"); },
        "Edit did not update Git/history");
    action("undo");
    check(sci.CharAt(0) == 'i', "Undo did not restore original text");
    action("redo");
    check(sci.CharAt(0) == '/', "Redo did not restore the edit");
    action("save");
    check(!sci.Modify(), "Save did not set a save point");
    std::ifstream saved(source, std::ios::binary);
    std::string bytes{std::istreambuf_iterator<char>(saved), {}};
    check(bytes.starts_with("// a\r\nint answer"), "Save changed line endings");
    action("new");
    check(gtk_notebook_get_n_pages(book) == 2 && editor(book).Length() == 0, "New document did not open a tab");
    open(app, source);
    check(gtk_notebook_get_n_pages(book) == 2 && editor(book).Length() == sci.Length(), "Reopen duplicated a tab");
    auto selectTab = [&](int number) {
        g_action_group_activate_action(G_ACTION_GROUP(frame), "select-tab", g_variant_new_int32(number));
    };
    selectTab(9);
    check(gtk_notebook_get_current_page(book) == 1, "Ctrl+9 did not select the last tab");
    selectTab(8);
    check(gtk_notebook_get_current_page(book) == 1, "An absent numbered tab changed the selection");
    selectTab(1);
    check(gtk_notebook_get_current_page(book) == 0, "Numbered tab selection failed");
    auto** tabKeys = gtk_application_get_accels_for_action(app, "win.select-tab(9)");
    check(g_strv_length(tabKeys) == 2, "Number row and keypad shortcuts were not registered");
    g_strfreev(tabKeys);
    action("next-tab");
    action("close");
    check(gtk_notebook_get_n_pages(book) == 1, "Closing a tab closed the wrong document");
    for (auto [command, expected] : std::initializer_list<std::pair<const char*, fs::path>>{
        {"copy-name", source.filename()}, {"copy-dir", source.parent_path()}, {"copy-path", source}})
    {
        action(command);
        auto* clipboard = gtk_widget_get_clipboard(GTK_WIDGET(frame), GDK_SELECTION_CLIPBOARD);
        auto* text = gtk_clipboard_wait_for_text(clipboard);
        bool correct = text && expected == text;
        g_free(text);
        check(correct, "File clipboard command copied incorrect text");
    }
    // Wayland compositors report clipboard changes only to the window with keyboard focus,
    // and headless compositors without a keyboard never grant it. X11 reports them regardless.
    gtk_window_present(frame);
    for (auto deadline = g_get_monotonic_time() + 3 * G_TIME_SPAN_SECOND;
         !gtk_window_is_active(frame) && g_get_monotonic_time() < deadline;)
    {
        while (g_main_context_iteration(nullptr, FALSE)) {}
        g_usleep(5000);
    }
    if (!gtk_window_is_active(frame))
        std::cerr << "Skipped clipboard history check: the display did not give the editor keyboard focus.\n";
    else
    {
        auto* clipboard = gtk_widget_get_clipboard(GTK_WIDGET(frame), GDK_SELECTION_CLIPBOARD);
        for (auto text : {"older 🌙\nentry", "latest entry"})
        {
            gtk_clipboard_set_text(clipboard, text, -1);
            // Give the display backend time to report the clipboard change.
            auto deadline = g_get_monotonic_time() + 150 * G_TIME_SPAN_MILLISECOND;
            waitFor([&] { return g_get_monotonic_time() >= deadline; }, "Clipboard notification loop stalled");
        }
        bool historySelected = false;
        g_idle_add([](gpointer data) -> gboolean {
            auto* windows = gtk_window_list_toplevels();
            for (auto* item = windows; item; item = item->next)
            {
                if (!GTK_IS_DIALOG(item->data) || !gtk_widget_get_visible(GTK_WIDGET(item->data)))
                    continue;
                auto* list = GTK_LIST_BOX(childOfType(GTK_WIDGET(item->data), GTK_TYPE_LIST_BOX));
                if (list)
                    for (int i = 0; auto* row = gtk_list_box_get_row_at_index(list, i); ++i)
                    {
                        auto* label = GTK_LABEL(childOfType(GTK_WIDGET(row), GTK_TYPE_LABEL));
                        if (g_str_equal(gtk_label_get_text(label), "older 🌙 entry"))
                        {
                            gtk_list_box_select_row(list, row);
                            *static_cast<bool*>(data) = true;
                            break;
                        }
                    }
                gtk_dialog_response(GTK_DIALOG(item->data), GTK_RESPONSE_ACCEPT);
            }
            g_list_free(windows);
            return G_SOURCE_REMOVE;
        }, &historySelected);
        sci.GotoPos(0);
        action("paste-history");
        check(historySelected, "Clipboard history did not retain the earlier copy");
        waitFor([&] { return sci.StringOfRange({0, 5}) == "older"; }, "Clipboard history did not paste");
        check(sci.StringOfRange({0, 17}) == "older 🌙\r\nentry", "Clipboard history damaged multi-line text");
        sci.Undo();
    }
    action("new");
    auto whitespace = editor(book);
    whitespace.SetTabWidth(4);
    whitespace.SetText("é\tname  \r\n\t\"x\ty\"  \r\n");
    auto textOf = [&] { return whitespace.StringOfRange({0, whitespace.Length()}); };
    action("tabs-to-spaces");
    check(textOf() == "é   name  \r\n    \"x\ty\"  \r\n", "Tab expansion lost columns or changed a quoted literal");
    action("spaces-to-tabs");
    check(textOf() == "é\tname  \r\n\t\"x\ty\"\t\r\n", "Spaces did not contract to tab stops");
    whitespace.SetSel(0, whitespace.LineEndPosition(0));
    action("trim");
    check(textOf() == "é\tname\r\n\t\"x\ty\"\t\r\n", "Selective trim changed text outside the selection");
    whitespace.Undo();
    check(textOf() == "é\tname  \r\n\t\"x\ty\"\t\r\n", "Selective trim did not undo");
    whitespace.SetSel(0, 0);
    action("trim");
    check(textOf() == "é\tname\r\n\t\"x\ty\"\r\n", "Whole-document trim changed line endings");
    whitespace.SetText("first\r\nsecond\r\nthird");
    whitespace.SetSel(0, whitespace.LineEndPosition(1));
    action("join-lines");
    check(textOf() == "first second\r\nthird", "Join Lines crossed the selection boundary");
    whitespace.Undo();
    check(textOf() == "first\r\nsecond\r\nthird", "Join Lines lost line endings on undo");
    std::string longLine;
    for (int i = 0; i < 1000; ++i)
        longLine += "wide line ";
    whitespace.SetText(longLine.c_str());
    whitespace.SelectAll();
    action("split-lines");
    check(whitespace.LineCount() > 1, "Split Lines did not wrap at the editor width");
    whitespace.Undo();
    check(textOf() == longLine, "Split Lines did not undo as one edit");
    whitespace.SetText("a.*b aXYZb a.*b");
    whitespace.SetSel(4, 0);
    action("find-selected-next");
    check(whitespace.SelectionStart() == 11 && whitespace.SelectionEnd() == 15,
          "Find Selected Next did not search the reversed selection literally");
    action("find-selected-previous");
    check(whitespace.SelectionStart() == 0 && whitespace.SelectionEnd() == 4,
          "Find Selected Previous missed the earlier match");
    action("find-selected-previous");
    check(whitespace.SelectionStart() == 11, "Find Selected Previous did not wrap");
    auto sort = [&](bool numericAndUnique) {
        g_idle_add([](gpointer data) -> gboolean {
            auto* windows = gtk_window_list_toplevels();
            for (auto* item = windows; item; item = item->next)
            {
                if (!GTK_IS_DIALOG(item->data) || !gtk_widget_get_visible(GTK_WIDGET(item->data)))
                    continue;
                auto* dialog = GTK_DIALOG(item->data);
                auto* children = gtk_container_get_children(GTK_CONTAINER(gtk_dialog_get_content_area(dialog)));
                for (auto* node = children; node; node = node->next)
                {
                    if (!GTK_IS_CHECK_BUTTON(node->data))
                        continue;
                    std::string_view label = gtk_button_get_label(GTK_BUTTON(node->data));
                    if (GPOINTER_TO_INT(data) && (label.find("numbers") != label.npos || label.find("duplicate") != label.npos))
                        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(node->data), TRUE);
                }
                g_list_free(children);
                gtk_dialog_response(dialog, GTK_RESPONSE_ACCEPT);
            }
            g_list_free(windows);
            return G_SOURCE_REMOVE;
        }, GINT_TO_POINTER(numericAndUnique));
        action("sort-lines");
    };
    whitespace.SetText("item10\r\nitem2\r\nitem2\r\n");
    whitespace.GotoPos(0);
    sort(true);
    check(textOf() == "item2\r\nitem10\r\n", "Numeric sort or duplicate removal lost a line ending");
    whitespace.Undo();
    check(textOf() == "item10\r\nitem2\r\nitem2\r\n", "Sort did not undo as one edit");
    whitespace.SetText("Xb!\r\nYa?\r\n");
    whitespace.SetSelectionMode(Scintilla::SelectionMode::Rectangle);
    whitespace.SetRectangularSelectionAnchor(1);
    whitespace.SetRectangularSelectionCaret(whitespace.PositionFromLine(1) + 2);
    sort(false);
    check(textOf() == "Xa!\r\nYb?\r\n", "Rectangular sort changed surrounding columns");
    whitespace.SetSelectionMode(Scintilla::SelectionMode::Stream);
    while (whitespace.CanUndo())
        whitespace.Undo();
    action("close");
    sci.GotoLine(0);
    check(!g_action_group_get_action_enabled(G_ACTION_GROUP(frame), "next-bookmark"),
          "Next Bookmark was enabled without a bookmark");
    SCNotification bookmarkClick{};
    bookmarkClick.nmhdr.code = SCN_MARGINCLICK;
    bookmarkClick.margin = 3;
    bookmarkClick.position = 0;
    g_signal_emit_by_name(editorWidget, SCINTILLA_NOTIFY, 0, &bookmarkClick);
    check(sci.MarkerGet(0) & (1 << 4), "Clicking the bookmark gutter did not add a bookmark");
    sci.GotoLine(1);
    action("bookmark");
    action("next-bookmark");
    check(sci.LineFromPosition(sci.CurrentPos()) == 0, "Next Bookmark did not wrap");
    action("previous-bookmark");
    check(sci.LineFromPosition(sci.CurrentPos()) == 1, "Previous Bookmark did not wrap");
    action("clear-bookmarks");
    auto* markedFile = g_file_new_for_path(source.c_str());
    check(sci.MarkerNext(0, 1 << 4) == -1 && Preferences::get().bookmarks(markedFile).empty(),
          "Clear Bookmarks left a visible or persisted bookmark");
    g_object_unref(markedFile);
    auto logfile = root / "follow.log";
    std::ofstream(logfile) << "first\n";
    open(app, logfile);
    auto log = editor(book);
    action("follow-file");
    check(log.ReadOnly() && log.CurrentPos() == log.Length(), "Follow File did not protect the tab at EOF");
    std::ofstream(logfile, std::ios::app) << "second 🌙\n";
    waitFor([&] { return log.StringOfRange({0, log.Length()}) == "first\nsecond 🌙\n"; },
            "Follow File missed appended text");
    check(!log.Modify() && log.CurrentPos() == log.Length(), "Following an append dirtied the buffer or lost EOF");
    auto rotated = root / "replacement.log";
    std::ofstream(rotated) << "rotated\n";
    fs::rename(rotated, logfile);
    waitFor([&] { return log.StringOfRange({0, log.Length()}) == "rotated\n"; }, "Follow File missed replacement");
    std::ofstream(logfile, std::ios::app) << "after rotation\n";
    waitFor([&] { return log.StringOfRange({0, log.Length()}) == "rotated\nafter rotation\n"; },
            "Follow File stopped monitoring after rotation");
    action("follow-file");
    check(!log.ReadOnly() && !log.Modify(), "Stopping Follow File did not restore editability");
    action("close");
    auto trashFile = root / "trash-me.txt";
    std::ofstream(trashFile) << "trash fixture";
    open(app, trashFile);
    auto trashEditor = editor(book);
    action("auto-save");
    trashEditor.InsertText(0, "saved ");
    auto autoSavePage = gtk_notebook_get_current_page(book);
    gtk_notebook_set_current_page(book, 0);
    std::string firstWord;
    std::ifstream(trashFile) >> firstWord;
    check(!trashEditor.Modify() && firstWord == "saved", "Auto Save did not save the outgoing tab");
    gtk_notebook_set_current_page(book, autoSavePage);
    trashEditor.InsertText(0, "buffer ");
    std::ofstream(trashFile) << "external replacement";
    gtk_notebook_set_current_page(book, 0);
    std::ifstream(trashFile) >> firstWord;
    check(trashEditor.Modify() && firstWord == "external", "Auto Save overwrote an external change or cleared the edit");
    gtk_notebook_set_current_page(book, autoSavePage);
    action("auto-save");
    trashEditor.Undo();
    auto trashTab = gtk_notebook_get_current_page(book);
    auto replyToTrash = [](int response) {
        g_idle_add(+[](gpointer data) -> gboolean {
            auto* windows = gtk_window_list_toplevels();
            for (auto* item = windows; item; item = item->next)
                if (GTK_IS_MESSAGE_DIALOG(item->data) && gtk_widget_get_visible(GTK_WIDGET(item->data)))
                    gtk_dialog_response(GTK_DIALOG(item->data), GPOINTER_TO_INT(data));
            g_list_free(windows);
            return G_SOURCE_REMOVE;
        }, GINT_TO_POINTER(response));
    };
    replyToTrash(GTK_RESPONSE_CANCEL);
    action("delete-file");
    check(fs::exists(trashFile) && gtk_notebook_get_current_page(book) == trashTab,
          "Cancelling Move File to Trash changed the tab or file");
    auto pagesBeforeTrash = gtk_notebook_get_n_pages(book);
    replyToTrash(GTK_RESPONSE_ACCEPT);
    action("delete-file");
    check(!fs::exists(trashFile) && gtk_notebook_get_n_pages(book) == pagesBeforeTrash - 1,
          "Moving a file to Trash did not close its tab and remove its directory entry");
    auto closed = root / "closed.txt";
    std::ofstream(closed) << "one two three\n";
    open(app, closed);
    g_idle_add([](gpointer) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next)
        {
            if (!GTK_IS_DIALOG(item->data) || !gtk_widget_get_visible(GTK_WIDGET(item->data)))
                continue;
            auto* search = GTK_ENTRY(childOfType(GTK_WIDGET(item->data), GTK_TYPE_SEARCH_ENTRY));
            if (search)
                gtk_entry_set_text(search, "sample");
            gtk_dialog_response(GTK_DIALOG(item->data), GTK_RESPONSE_ACCEPT);
        }
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }, nullptr);
    action("tab-list");
    check(std::string_view(gtk_window_get_title(frame)).find("sample file.cpp") != std::string_view::npos,
          "Filtering the tab list did not switch to the chosen document");
    open(app, closed);
    editor(book).SetSel(7, 4);
    action("close");
    action("reopen");
    check(editor(book).Anchor() == 7 && editor(book).CurrentPos() == 4 &&
          std::string_view(gtk_window_get_title(frame)).find("closed.txt") != std::string_view::npos,
          "Reopen Closed Tab lost the document or reversed selection");
    action("close");
    action("new");
    action("new");
    open(app, source);
    action("close-others");
    check(gtk_notebook_get_n_pages(book) == 1 && editor(book).Length() == sci.Length(),
          "Close Other Tabs closed the selected document");
    Preferences::get().setFont("DejaVu Sans Mono Bold Italic 12");
    action("font-smoothing");
    check(sci.FontQuality() == Scintilla::FontQuality::QualityLcdOptimized &&
          cairo_font_options_get_antialias(gtk_widget_get_font_options(editorWidget)) == CAIRO_ANTIALIAS_SUBPIXEL,
          "Font smoothing did not reach the GTK renderer");
    action("theme");
    check(sci.StyleGetBold(STYLE_DEFAULT) && sci.StyleGetItalic(STYLE_DEFAULT) && sci.StyleGetFont(STYLE_DEFAULT) == "DejaVu Sans Mono" && sci.StyleGetSizeFractional(0) == 1200,
          "Editor font did not propagate to lexer styles");
    check(sci.StyleGetFore(5) == 0xFF0000 && sci.StyleGetBold(5), "Light C++ keyword styling was lost");
    check(sci.StyleGetBack(0) == 0xFFFFFF, "Light theme was not applied");
    check(sci.CaretLineFrame() == 1 && sci.CaretLineVisibleAlways() && !sci.CaretLineHighlightSubLine() &&
          sci.ElementColour(Scintilla::Element::CaretLineBack) == 0x50000000,
          "Light theme lost its full-line caret outline");
    action("theme");
    check(sci.StyleGetFore(5) == 0x727BFF && !sci.StyleGetBold(5) && sci.StyleGetFore(16) == 0xFFA8D2,
          "C++ keyword colors or weight differ from the Windows dark palette");
    check(sci.StyleGetBack(0) == 0x141312, "Dark theme was not restored");
    check(sci.ElementColour(Scintilla::Element::CaretLineBack) == 0x50FFFFFF &&
          sci.CaretLineLayer() == Scintilla::Layer::UnderText, "Dark caret outline did not adapt to the background");
    action("system-theme");
    auto* settings = gtk_settings_get_default();
    gchar* previousTheme = nullptr;
    g_object_get(settings, "gtk-theme-name", &previousTheme, nullptr);
    g_object_set(settings, "gtk-theme-name", "Adwaita", "gtk-application-prefer-dark-theme", FALSE, nullptr);
    check(sci.StyleGetBack(0) == 0xFFFFFF, "System theme did not follow GTK light mode");
    g_object_set(settings, "gtk-application-prefer-dark-theme", TRUE, nullptr);
    check(sci.StyleGetBack(0) == 0x141312, "System theme did not follow a live GTK dark-mode change");
    action("system-theme");
    g_object_set(settings, "gtk-theme-name", previousTheme, nullptr);
    g_free(previousTheme);
    fs::create_directories(root / "nested" / "module");
    std::ofstream(root / "nested" / "module" / "pending.txt") << "pending";
    open(app, root);
    auto* folder = g_file_new_for_path(root.c_str());
    auto* cancel = g_cancellable_new();
    auto marks = readWorkspaceStatus(folder, cancel);
    g_object_unref(cancel);
    g_object_unref(folder);
    check(marks && marks->at(source).worktree == 'M' && marks->at(root / "src").summary() == 'M', "Git status or folder aggregation failed");

    auto* workspace = GTK_WIDGET(g_object_get_data(G_OBJECT(frame), "workspace-pane"));
    auto* changes = GTK_TREE_VIEW(childOfType(workspace, GTK_TYPE_TREE_VIEW, "workspace-git-changes"));
    waitFor([&] { return changes && gtk_widget_get_mapped(GTK_WIDGET(changes)); },
            "Git Changes was not the default workspace view");
    auto* changedModel = gtk_tree_view_get_model(changes);
    auto hasRow = [&](const char* text, GtkTreeIter* parent, GtkTreeIter& found) {
        for (bool valid = gtk_tree_model_iter_children(changedModel, &found, parent); valid;
             valid = gtk_tree_model_iter_next(changedModel, &found))
        {
            char* label = nullptr;
            gtk_tree_model_get(changedModel, &found, 0, &label, -1);
            bool matches = g_strcmp0(label, text) == 0;
            g_free(label);
            if (matches) return true;
        }
        return false;
    };
    GtkTreeIter directory, changedFile;
    waitFor([&] { return hasRow("nested/module", nullptr, directory) && hasRow("pending.txt", &directory, changedFile); },
            "Git Changes did not group an untracked file by its full workspace-relative folder");
    check(!hasRow(".editorconfig", nullptr, changedFile), "Git Changes included an unchanged tracked file");
    auto reviewRoot = home / "file-review";
    fs::create_directories(reviewRoot);
    for (const auto* name : {"a.txt", "b.txt", "c.txt"})
        std::ofstream(reviewRoot / name) << "original";
    git(reviewRoot, {"init", "-q"});
    git(reviewRoot, {"add", "."});
    git(reviewRoot, {"-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "commit", "-qm", "base"});
    std::ofstream(reviewRoot / "a.txt") << "first";
    fs::remove(reviewRoot / "b.txt");
    std::ofstream(reviewRoot / "c.txt") << "last";
    open(app, reviewRoot);
    waitFor([&] { return hasRow("a.txt", nullptr, changedFile) && hasRow("c.txt", nullptr, changedFile); },
            "Review navigation fixture did not load");
    auto checkFileKey = [&](guint key, const char* name) {
        pressFunctionKey(key, GDK_SHIFT_MASK);
        check(std::string_view(gtk_window_get_title(frame)).find(name) != std::string_view::npos,
              "Shifted function key opened the wrong changed file");
    };
    checkFileKey(GDK_KEY_F10, "c.txt");
    checkFileKey(GDK_KEY_F9, "a.txt");
    checkFileKey(GDK_KEY_F9, "c.txt");
    checkFileKey(GDK_KEY_F10, "a.txt");
    action("close");
    open(app, reviewRoot / "c.txt");
    action("close");
    open(app, source);
    // A subfolder with only untracked files stays in All Files even when its parent is dirty.
    auto nestedPath = root / "nested";
    auto* nestedFolder = g_file_new_for_path(nestedPath.c_str());
    auto* probe = g_cancellable_new();
    check(!hasTrackedWorkspaceChanges(nestedFolder, probe), "Untracked files selected Git Changes");
    open(app, nestedPath);
    auto* allFiles = childOfType(workspace, GTK_TYPE_TREE_VIEW, "workspace-all-files");
    waitFor([&] { return gtk_widget_get_mapped(allFiles) && hasRow("module", nullptr, directory); },
            "Opening an untracked-only folder did not show All Files");
    git(root, {"add", "nested/module/pending.txt"});
    open(app, nestedPath);
    waitFor([&] { return gtk_widget_get_mapped(GTK_WIDGET(changes)); },
            "Opening a folder with only a staged addition did not show Git Changes");
    git(root, {"reset", "-q", "HEAD", "--", "nested"});
    g_object_unref(nestedFolder);
    g_object_unref(probe);
    open(app, root);
    waitFor([&] { return gtk_widget_get_mapped(GTK_WIDGET(changes)) && hasRow("nested/module", nullptr, directory); },
            "Reopening the tracked-modified workspace did not restore Git Changes");
    fs::remove(root / "nested" / "module" / "pending.txt");
    refreshWorkspaceStatus(workspace);
    waitFor([&] { return !hasRow("nested/module", nullptr, directory); }, "Git Changes retained an empty folder after refresh");
    auto* tree = GTK_TREE_VIEW(childOfType(workspace, GTK_TYPE_TREE_VIEW, "workspace-all-files"));
    auto* treeModel = gtk_tree_view_get_model(tree);
    action("reveal-file");
    waitFor([&] {
        GtkTreeIter iter;
        if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(tree), nullptr, &iter))
            return false;
        gchar* name = nullptr;
        gtk_tree_model_get(treeModel, &iter, 0, &name, -1);
        bool selected = name && source.filename() == name;
        g_free(name);
        return selected;
    }, "Show in File Tree did not reveal a nested file");
    auto hasSibling = [&](const char* name) {
        GtkTreeIter active, parent, child;
        if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(tree), nullptr, &active) ||
            !gtk_tree_model_iter_parent(treeModel, &parent, &active) ||
            !gtk_tree_model_iter_children(treeModel, &child, &parent))
            return false;
        do
        {
            gchar* label = nullptr;
            gtk_tree_model_get(treeModel, &child, 0, &label, -1);
            bool matches = g_strcmp0(label, name) == 0;
            g_free(label);
            if (matches)
                return true;
        } while (gtk_tree_model_iter_next(treeModel, &child));
        return false;
    };
    auto created = source.parent_path() / "created.tmp";
    auto renamed = source.parent_path() / "renamed.tmp";
    std::ofstream(created) << "sample";
    waitFor([&] { return hasSibling("created.tmp"); }, "File tree missed an external creation");
    fs::rename(created, renamed);
    waitFor([&] { return !hasSibling("created.tmp") && hasSibling("renamed.tmp"); }, "File tree missed a rename");
    fs::remove(renamed);
    waitFor([&] { return !hasSibling("renamed.tmp"); }, "File tree missed a deletion");

    auto needle = root / "search.txt";
    std::ofstream(needle) << "🌙 café test42 test81\n";
    std::ofstream(root / "skip.md") << "🌙 café test42\n";
    auto nested = root / "nested-search";
    fs::create_directories(nested / "Omit");
    std::ofstream(nested / ".hidden.REVSEARCH") << "test73";
    std::ofstream(nested / "Omit" / "excluded.revsearch") << "test84";
    std::ofstream(root / "root.revsearch") << "test95";
    bool searched = false;
    g_idle_add([](gpointer data) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        GtkWidget* dialog = nullptr;
        for (auto* item = windows; item; item = item->next)
            if (GTK_IS_DIALOG(item->data) && gtk_widget_get_visible(GTK_WIDGET(item->data)))
                dialog = GTK_WIDGET(item->data);
        g_list_free(windows);
        if (!dialog)
            return G_SOURCE_REMOVE;
        auto* query = GTK_ENTRY(childOfType(dialog, GTK_TYPE_SEARCH_ENTRY));
        auto* glob = GTK_ENTRY(childOfType(dialog, GTK_TYPE_ENTRY, "file-pattern"));
        auto* regex = GTK_TOGGLE_BUTTON(childOfType(dialog, GTK_TYPE_CHECK_BUTTON));
        auto* tree = GTK_TREE_VIEW(childOfType(dialog, GTK_TYPE_TREE_VIEW));
        gtk_entry_set_text(query, "test[0-9]+");
        gtk_entry_set_text(glob, "*.revsearch;*.txt");
        gtk_toggle_button_set_active(regex, TRUE);
        auto* recursive = GTK_TOGGLE_BUTTON(childOfType(dialog, GTK_TYPE_CHECK_BUTTON, "search-subfolders"));
        auto* filenames = GTK_TOGGLE_BUTTON(childOfType(dialog, GTK_TYPE_CHECK_BUTTON, "filenames-only"));
        auto* exclusions = GTK_ENTRY(childOfType(dialog, GTK_TYPE_ENTRY, "excluded-folders"));
        gtk_entry_set_text(exclusions, ".git;.svn;omit");
        auto* model = gtk_tree_view_get_model(tree);
        auto searchCount = [&](int expected) {
            g_signal_emit_by_name(glob, "activate");
            auto deadline = g_get_monotonic_time() + 5 * G_TIME_SPAN_SECOND;
            while (!gtk_tree_model_iter_n_children(model, nullptr) && g_get_monotonic_time() < deadline)
            {
                while (g_main_context_iteration(nullptr, FALSE)) {}
                g_usleep(5000);
            }
            return gtk_tree_model_iter_n_children(model, nullptr) == expected;
        };
        bool scopes = searchCount(4);
        gtk_toggle_button_set_active(recursive, FALSE);
        scopes &= searchCount(3);
        gtk_toggle_button_set_active(filenames, TRUE);
        gtk_entry_set_text(glob, "*.revsearch");
        gtk_entry_set_text(query, "");
        scopes &= searchCount(1);
        gtk_toggle_button_set_active(filenames, FALSE);
        gtk_entry_set_text(query, "test[0-9]+");
        gtk_entry_set_text(glob, "*.txt");
        scopes &= searchCount(2);
        GtkTreeIter second;
        if (gtk_tree_model_iter_nth_child(model, &second, nullptr, 1))
        {
            gtk_tree_selection_select_iter(gtk_tree_view_get_selection(tree), &second);
            gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
            auto* parent = gtk_window_get_transient_for(GTK_WINDOW(dialog));
            auto* book = GTK_NOTEBOOK(childOfType(GTK_WIDGET(parent), GTK_TYPE_NOTEBOOK));
            auto doc = editor(book);
            scopes &= gtk_widget_get_visible(dialog) &&
                      doc.StringOfRange({doc.SelectionStart(), doc.SelectionEnd()}) == "test81";
        }
        gtk_entry_set_text(query, "test42");
        scopes &= searchCount(1);
        GtkTreeIter iter;
        bool found = scopes && gtk_tree_model_get_iter_first(model, &iter);
        if (found)
            gtk_tree_selection_select_iter(gtk_tree_view_get_selection(tree), &iter);
        *static_cast<bool*>(data) = found;
        gtk_dialog_response(GTK_DIALOG(dialog), found ? GTK_RESPONSE_ACCEPT : GTK_RESPONSE_CLOSE);
        return G_SOURCE_REMOVE;
    }, &searched);
    action("find-folder");
    waitFor([&] { return searched; }, "Folder search did not return results");
    check(editor(book).SelectionStart() == std::string("🌙 café ").size() &&
          editor(book).StringOfRange({editor(book).SelectionStart(), editor(book).SelectionEnd()}) == "test42",
          "Folder regex, file filtering, or UTF-8 result navigation failed");
    auto filters = Preferences::get().history("folder-search", "patterns");
    check(filters.size() == 3 && filters.front() == "*.txt" && Preferences::get().excludedSearchFolders() == ".git;.svn;omit",
          "Search did not remember distinct file patterns and excluded folders");
    action("close");

    auto header = root / "src" / "lib.h";
    std::ofstream(header) << "#pragma once\n";
    Includes::Buffers edits{{Includes::Key(source), "#include \"lib.h\"\n#include <vector>\n"}};
    std::atomic_bool stop{false};
    auto graph = Includes::Scan(root, header, edits, stop);
    check(graph.edges.size() == 1, "Include graph missed unsaved incoming include");

    for (auto encoding : {Encoding::Utf8Bom, Encoding::Utf16LE, Encoding::Utf16BE, Encoding::Utf32LE, Encoding::Utf32BE})
    {
        std::string original = "Grüße 🌙\r\n", encoded = original;
        Encoding detected;
        check(encodeFile(encoded, encoding, nullptr) && decodeFile(encoded, detected, nullptr) &&
              detected == encoding && encoded == original, "Unicode round trip failed");
    }

    auto* clangd = g_find_program_in_path("clangd");
    if (clangd)
    {
        g_free(clangd);
        auto counterpart = source;
        counterpart.replace_extension(".h");
        std::ofstream(counterpart) << "int answer();\n";
        // Release an error dialog if clangd fails, so a failed lookup produces a test failure.
        guint timeout = g_timeout_add_seconds(15, [](gpointer) -> gboolean {
            auto* windows = gtk_window_list_toplevels();
            for (auto* item = windows; item; item = item->next)
                if (GTK_IS_DIALOG(item->data) && gtk_widget_get_visible(GTK_WIDGET(item->data)))
                    gtk_dialog_response(GTK_DIALOG(item->data), GTK_RESPONSE_CANCEL);
            g_list_free(windows);
            return G_SOURCE_CONTINUE;
        }, nullptr);
        action("corresponding");
        g_source_remove(timeout);
        check(std::string_view(gtk_window_get_title(frame)).find("sample file.h") != std::string_view::npos,
            "clangd did not find the matching header");
        action("back");
        check(std::string_view(gtk_window_get_title(frame)).find("sample file.cpp") != std::string_view::npos,
            "Back did not return to the source file");
        action("forward");
        check(std::string_view(gtk_window_get_title(frame)).find("sample file.h") != std::string_view::npos,
            "Forward did not reopen the header");
        action("close");
    }

    auto markup = root / "example.xml";
    std::ofstream(markup) << "  <a/>\r\n\r\n  <b/>\r\n";
    open(app, markup);
    auto xml = editor(book);
    action("automatic-completion");
    xml.GotoPos(0);
    xml.BeginUndoAction();
    std::string tags = "<ns:parent><child></child><empty attr='>'/><!--<fake>--></";
    xml.AddText(tags.size(), tags.data());
    typed('/');
    check(xml.AutoCActive(), "Typing a closing XML tag did not open completion");
    xml.AutoCComplete();
    check(xml.StringOfRange({0, xml.CurrentPos()}) == tags + "ns:parent>", "Wrong enclosing XML tag offered");
    xml.EndUndoAction();
    xml.Undo();
    action("automatic-completion");
    xml.SetSel(2, 6);
    action("comment");
    check(xml.StringOfRange({0, xml.LineEndPosition(0)}) == "  <!--<a/>-->" &&
          xml.StringOfRange({xml.SelectionStart(), xml.SelectionEnd()}) == "<a/>", "Comment did not wrap the selected XML fragment");
    action("uncomment");
    check(xml.StringOfRange({0, xml.LineEndPosition(0)}) == "  <a/>", "Uncomment did not remove the enclosing delimiters");
    xml.Undo();
    xml.Undo();
    auto detectedLexer = xml.Lexer();
    chooseOption("syntax-language", "Python");
    check(xml.Lexer() == 2 && !xml.Modify(), "Manual language selection altered file contents or missed Python");
    xml.GotoLine(0);
    action("toggle-comment");
    check(xml.StringOfRange({0, 4}) == "  #<", "Manual language selection did not update comment commands");
    xml.Undo();
    chooseOption("syntax-language", "Automatic");
    check(xml.Lexer() == detectedLexer, "Automatic language selection did not restore the XML lexer");
    xml.SelectAll();
    action("toggle-comment");
    check(xml.StringOfRange({0, xml.Length()}) == "  <!--<a/>-->\r\n\r\n  <!--<b/>-->\r\n",
          "XML line comments lost indentation, blank lines, or paired delimiters");
    xml.SelectAll();
    action("toggle-comment");
    xml.SetSel(6, 2);
    action("block-comment");
    check(xml.StringOfRange({xml.SelectionStart(), xml.SelectionEnd()}) == "<a/>" && xml.CurrentPos() == 6,
          "Block commenting lost the reversed selection");
    action("block-comment");
    check(xml.StringOfRange({0, xml.Length()}) == "  <a/>\r\n\r\n  <b/>\r\n" && xml.CurrentPos() == 2,
          "Uncommenting the selected block changed the surrounding XML");
    action("save");
    action("close");

    auto extensionless = root / "extensionless";
    std::ofstream(extensionless) << "<?xml version='1.0'?>";
    open(app, extensionless);
    check(editor(book).Lexer() == detectedLexer, "Extensionless XML did not select the XML lexer");
    chooseOption("syntax-language", "Python");
    check(editor(book).Lexer() == 2, "First-line detection displaced the manual override");
    chooseOption("syntax-language", "Automatic");
    check(editor(book).Lexer() == detectedLexer, "Automatic did not restore first-line detection");
    action("close");

    auto mappedPath = root / "exact.revmap";
    std::ofstream(snippetDir / "userconfig") << "\xef\xbb\xbf[language]\r\nPython=revmap;revsecondary\r\n"
        "[autolanguage]\r\nXml=revmap;revauto\r\n[filelanguage]\r\nXml=some/path/NAMED.REVMAP\r\n"
        "[pathlanguage]\r\n000=" << mappedPath.string() << "*Xml\r\n"
        "[lang_Python]\r\nDetectionString+=usepython\r\nDetectionStringExts=xml\r\n"
        "[hiddenLangs]\r\nPython=hidden\r\n";
    for (const auto& [name, lexer] : std::initializer_list<std::pair<const char*, int>>{
             {"EXAMPLE.REVMAP", 2}, {"example.revauto", detectedLexer}, {"named.revmap", detectedLexer},
             {"exact.revmap", detectedLexer}, {"marked.xml", 2}})
    {
        auto file = root / name;
        std::ofstream(file) << (file.extension() == ".xml" ? "# usepython" : "sample");
        open(app, file);
        check(editor(book).Lexer() == lexer, "Imported syntax associations selected the wrong lexer");
        action("close");
    }
    auto menuLanguages = availableLanguages(false);
    check(std::find(menuLanguages.begin(), menuLanguages.end(), "Python") == menuLanguages.end(),
          "A hidden language was listed in the syntax selector");
    fs::remove(snippetDir / "userconfig");

    auto lexerFile = snippetDir / "project.bplex";
    std::ofstream(lexerFile) << "[language]\r\nPython=revlexer\r\n[SCLEX_PYTHON]\r\nProp_fold=0\r\n"
        "[lang_Python]\r\nCommentLine=--~\r\nKeywords1=projectkeyword\r\nautocompletion=projectcompletion\r\n"
        "FunctionRegex=^routine [a-z]+\\(\\)~\r\nFunctionRegexTrim=routine ~\r\n";
    auto projectFile = root / "example.revlexer";
    std::ofstream(projectFile) << "projectkeyword\nroutine zeta()\nroutine alpha()\n";
    open(app, projectFile);
    auto projectEditor = editor(book);
    projectEditor.Colourise(0, -1);
    check(projectEditor.Lexer() == 2 && projectEditor.StyleAt(0) == 5 && projectEditor.PropertyInt("fold", 1) == 0,
          "The project language definition did not apply its keywords and lexer property");
    auto projectWords = languageWords("Python");
    check(std::find(projectWords.begin(), projectWords.end(), "projectcompletion") != projectWords.end(),
          "The project language definition did not supply its completion words");
    projectEditor.GotoPos(0);
    action("toggle-comment");
    check(projectEditor.StringOfRange({0, 2}) == "--", "Custom line comments were ignored");
    projectEditor.Undo();
    bool projectFunctions = false;
    g_idle_add([](gpointer data) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        for (auto* it = windows; it; it = it->next)
        {
            if (!GTK_IS_DIALOG(it->data) || !gtk_widget_get_visible(GTK_WIDGET(it->data))) continue;
            auto* dialog = GTK_DIALOG(it->data);
            auto* tree = GTK_TREE_VIEW(childOfType(GTK_WIDGET(dialog), GTK_TYPE_TREE_VIEW));
            if (tree)
            {
                auto* model = gtk_tree_view_get_model(tree);
                GtkTreeIter first;
                if (gtk_tree_model_get_iter_first(model, &first))
                {
                    char* label = nullptr;
                    gtk_tree_model_get(model, &first, 0, &label, -1);
                    *static_cast<bool*>(data) = g_strcmp0(label, "alpha()") == 0;
                    g_free(label);
                }
            }
            gtk_dialog_response(dialog, GTK_RESPONSE_ACCEPT);
        }
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }, &projectFunctions);
    action("functions");
    check(projectFunctions && projectEditor.CurrentPos() == projectEditor.PositionFromLine(2),
          "Custom function matching, name ordering, or source navigation failed");
    action("close");
    std::ofstream(lexerFile) << "[lexers]\nProjectSyntax=Review Workflow\n"
        "[ProjectSyntax]\nLexer=1100\nProp_stylenumbers=1\nProp_linecomment=//\n"
        "Style7=Command;$(KEYWORDS)\n"
        "[variables]\nWorkflowExtension=workflow\n[language]\nReview Workflow=$(WorkflowExtension)\n[lang_Review Workflow]\nKeywords1=review\nCommentLine=//\n";
    auto workflow = root / "example.workflow";
    std::ofstream(workflow) << "REVIEW 42 // inspect\n";
    open(app, workflow);
    auto simple = editor(book);
    simple.Colourise(0, -1);
    check(simple.Lexer() == 1100 && simple.StyleAt(0) == 7 && simple.StyleAt(7) == 3 && simple.StyleAt(12) == 2,
          "The Windows simple lexer did not identify custom keywords, numbers and comments");
    check(simple.StyleGetBold(7) && simple.StyleGetFore(7) == 0xffaae2,
          "The custom lexer's configured keyword style was not rendered");
    auto configuredLanguages = availableLanguages(false);
    check(std::find(configuredLanguages.begin(), configuredLanguages.end(), "Review Workflow") != configuredLanguages.end(),
          "The custom language is missing from the syntax selector");
    action("close");
    fs::remove(lexerFile);

    auto unicodeFile = root / "unicode-breaks.cpp";
    std::ofstream(root / ".editorconfig", std::ios::app) << "[unicode-breaks.cpp]\ncharset = utf-8\n"
        "trim_trailing_whitespace = true\ninsert_final_newline = true\n";
    std::string separators = "first \xc2\x85second\t\xe2\x80\xa8third  \xe2\x80\xa9";
    std::ofstream(unicodeFile, std::ios::binary) << separators;
    open(app, unicodeFile);
    auto unicodeEditor = editor(book);
    check(unicodeEditor.LineCount() == 4 && unicodeEditor.PositionFromLine(1) == 8,
          "The C++ lexer did not recognize NEL, line separator, and paragraph separator");
    check(unicodeEditor.Representation("\x01") == "x01" && unicodeEditor.Representation("\x7f") == "x7F" &&
          unicodeEditor.Representation("\xc2\x9f") == "x9F", "Control characters did not use the Windows labels");
    unicodeEditor.InsertText(0, "X");
    action("save");
    std::ifstream savedUnicode(unicodeFile, std::ios::binary);
    std::string unicodeBytes(std::istreambuf_iterator<char>(savedUnicode), {});
    check(unicodeBytes == "Xfirst\xc2\x85second\xe2\x80\xa8third\xe2\x80\xa9" &&
          unicodeEditor.StringOfRange({0, unicodeEditor.Length()}) == unicodeBytes,
          "Saving did not preserve Unicode terminators and trim the corresponding lines");
    action("close");

    auto unknownA = root / "first.revtest", unknownB = root / "second.REVTEST";
    std::ofstream(unknownA) << "def one(): pass";
    std::ofstream(unknownB) << "def two(): pass";
    open(app, unknownA);
    chooseOption("syntax-language", "Python");
    action("close");
    open(app, unknownB);
    check(editor(book).Lexer() == 2 && !editor(book).Modify(), "Unknown extension did not inherit its saved syntax language");
    chooseOption("syntax-language", "Automatic");
    action("close");
    open(app, unknownA);
    check(editor(book).Lexer() != 2, "Clearing an extension override did not restore automatic detection");
    action("close");
    auto python = root / "script.py";
    std::ofstream(python) << "# sample\n";
    auto stylesFile = snippetDir / "userconfig";
    std::ofstream(stylesFile) << "\xef\xbb\xbf; imported from Windows\r\n[other]\r\nkeep=value\r\n"
        "[SCLEX_PYTHON]\r\nLexer=2\r\nLexerName=python\r\nStyle1=COMMENT LINE;0000FF;FFFFFF;DejaVu Sans Mono;6;14;;1\r\n";
    open(app, python);
    auto script = editor(book);
    check(script.StyleGetFore(5) == 0xFFAAE2 && script.StyleGetBold(5) && script.StyleGetBack(5) == 0x151515,
          "Python language palette or weight was lost in dark mode");
    check(script.StyleGetFore(1) == 0xffc99f && script.StyleGetItalic(1) && script.StyleGetUnderline(1) &&
          script.StyleGetSize(1) == 14 && script.StyleGetEOLFilled(1), "Windows userconfig style fields did not reach the editor");
    auto changeStyle = [&](int response) {
        g_idle_add([](gpointer data) -> gboolean {
            auto* windows = gtk_window_list_toplevels();
            for (auto* item = windows; item; item = item->next)
            {
                if (!GTK_IS_DIALOG(item->data) || g_strcmp0(gtk_window_get_title(GTK_WINDOW(item->data)), "Configure Styles")) continue;
                auto* dialog = GTK_WIDGET(item->data);
                auto* styles = GTK_COMBO_BOX(childOfType(dialog, GTK_TYPE_COMBO_BOX, "syntax-style"));
                gtk_combo_box_set_active_id(styles, "1");
                gtk_entry_set_text(GTK_ENTRY(childOfType(dialog, GTK_TYPE_ENTRY, "style-font")), "Serif");
                if (GPOINTER_TO_INT(data) == 2)
                {
                    gtk_entry_set_text(GTK_ENTRY(childOfType(dialog, GTK_TYPE_ENTRY, "style-extensions")), "revstyles,revsyntax");
                    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(childOfType(dialog, GTK_TYPE_CHECK_BUTTON, "style-hidden")), TRUE);
                }
                gtk_dialog_response(GTK_DIALOG(dialog), GPOINTER_TO_INT(data));
                g_idle_add([](gpointer dialog) -> gboolean {
                    gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_CLOSE);
                    return G_SOURCE_REMOVE;
                }, dialog);
            }
            g_list_free(windows);
            return G_SOURCE_REMOVE;
        }, GINT_TO_POINTER(response));
        action("configure-styles");
    };
    changeStyle(2);
    check(script.StyleGetFont(1) == "Serif" && !script.Modify(), "Saving a style did not refresh the open editor");
    auto menuSettings = languageMenuSettings("Python");
    check(menuSettings.hidden && menuSettings.extensions == "revstyles;revsyntax", "Style dialog did not save language associations");
    changeStyle(1);
    check(!script.StyleGetEOLFilled(1) && !script.StyleGetUnderline(1) && script.StyleGetFont(1) != "Serif",
          "Reset Style did not restore the language default");
    std::ifstream savedStyles(stylesFile, std::ios::binary);
    std::string styleBytes(std::istreambuf_iterator<char>(savedStyles), {});
    check(styleBytes.starts_with("\xef\xbb\xbf; imported from Windows\r\n[other]\r\nkeep=value\r\n") &&
          styleBytes.find("Style1=") == styleBytes.npos, "Resetting a style damaged unrelated settings or retained the override");
    script.SetText("# 🌙\r\ndef first():\r\n    pass\r\ndef second(arg):\r\n    pass\r\n");
    script.GotoLine(2);
    SCNotification foldClick{};
    foldClick.nmhdr.code = SCN_MARGINCLICK;
    foldClick.margin = 2;
    foldClick.position = script.PositionFromLine(1);
    auto* scriptWidget = childOfType(gtk_notebook_get_nth_page(book, gtk_notebook_get_current_page(book)), SCINTILLA_TYPE_OBJECT);
    foldClick.modifiers = SCMOD_CTRL;
    g_signal_emit_by_name(scriptWidget, SCINTILLA_NOTIFY, 0, &foldClick);
    check(!script.LineVisible(2) && script.LineVisible(4), "Ctrl-click folded outside the selected definition");
    foldClick.modifiers = SCMOD_SHIFT;
    g_signal_emit_by_name(scriptWidget, SCINTILLA_NOTIFY, 0, &foldClick);
    check(script.LineVisible(2), "Shift-click did not expand the selected definition");
    action("fold-current");
    check(!script.LineVisible(2) && script.LineVisible(4), "Toggle Current Fold hid the wrong function");
    g_idle_add([](gpointer) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next)
        {
            if (!GTK_IS_DIALOG(item->data) || !gtk_widget_get_visible(GTK_WIDGET(item->data)))
                continue;
            auto* spin = childOfType(GTK_WIDGET(item->data), GTK_TYPE_SPIN_BUTTON);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), 3);
            gtk_dialog_response(GTK_DIALOG(item->data), GTK_RESPONSE_ACCEPT);
        }
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }, nullptr);
    action("goto");
    check(script.LineVisible(2) && script.CurrentPos() == script.PositionFromLine(2),
          "Go to Line did not unfold and reveal the destination");
    action("fold-expand");
    action("fold-level-0");
    check(!script.LineVisible(2) && !script.LineVisible(4), "Folding level zero missed a Python function");
    action("fold-level-0");
    check(script.LineVisible(2) && script.LineVisible(4), "Folding level zero did not expand again");
    action("fold-all");
    check(!script.LineVisible(2) && !script.LineVisible(4), "Toggle All Folds missed a definition");
    action("folding-off");
    check(script.LineVisible(2) && script.LineVisible(4) && !script.MarginWidthN(2) && !sci.MarginWidthN(2),
          "Hiding the folding margin left hidden lines or a visible margin in another tab");
    action("folding-on");
    check(script.MarginWidthN(2) > 0 && sci.MarginWidthN(2) > 0, "Folding margin did not return");
    action("fold-collapse");
    check(!script.LineVisible(2), "Collapse All did not collapse definitions");
    action("fold-expand");
    bool listed = false;
    g_idle_add([](gpointer data) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next)
        {
            if (!GTK_IS_DIALOG(item->data) || !gtk_widget_get_visible(GTK_WIDGET(item->data)))
                continue;
            auto* dialog = GTK_DIALOG(item->data);
            auto* tree = GTK_TREE_VIEW(childOfType(GTK_WIDGET(dialog), GTK_TYPE_TREE_VIEW));
            if (tree)
            {
                auto* model = gtk_tree_view_get_model(tree);
                GtkTreeIter second;
                if (gtk_tree_model_iter_n_children(model, nullptr) == 2 &&
                    gtk_tree_model_iter_nth_child(model, &second, nullptr, 1))
                {
                    gtk_tree_selection_select_iter(gtk_tree_view_get_selection(tree), &second);
                    *static_cast<bool*>(data) = true;
                }
            }
            gtk_dialog_response(dialog, GTK_RESPONSE_ACCEPT);
        }
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }, &listed);
    action("functions");
    check(listed && script.CurrentPos() == script.PositionFromLine(3),
          "Functions did not navigate to the unsaved Python definition");
    action("save");
    action("close");

    auto western = root / "western.dat";
    std::ofstream(western, std::ios::binary) << "price \x80";
    open(app, western);
    g_idle_add([](gpointer) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next)
        {
            if (!GTK_IS_DIALOG(item->data) || !gtk_widget_get_visible(GTK_WIDGET(item->data)))
                continue;
            auto* choices = GTK_COMBO_BOX(childOfType(GTK_WIDGET(item->data), GTK_TYPE_COMBO_BOX));
            if (choices)
                gtk_combo_box_set_active(choices, 3); // Windows-1252
            gtk_dialog_response(GTK_DIALOG(item->data), GTK_RESPONSE_ACCEPT);
        }
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }, nullptr);
    action("reload-as");
    auto westernEditor = editor(book);
    auto westernText = [&] { return westernEditor.StringOfRange({0, westernEditor.Length()}); };
    check(westernText() == "price €", "Reload with Encoding did not decode Windows-1252");
    action("reload");
    check(westernText() == "price €", "Reload forgot the chosen encoding");
    westernEditor.AppendText(1, "!");
    action("save");
    std::ifstream westernFile(western, std::ios::binary);
    std::string westernBytes{std::istreambuf_iterator<char>(westernFile), {}};
    check(westernBytes == "price \x80!", "Windows-1252 save did not preserve source encoding");
    action("close");

    auto cyrillic = root / "cyrillic.dat";
    std::string russian = "Проверка кодировки текста. Эта строка написана на русском языке.\n";
    auto encoded = russian;
    check(encodeFile(encoded, static_cast<Encoding>(1251), nullptr), "Could not prepare Windows-1251 fixture");
    std::ofstream(cyrillic, std::ios::binary).write(encoded.data(), encoded.size());
    open(app, cyrillic);
    auto ru = editor(book);
    check(ru.StringOfRange({0, ru.Length()}) == russian, "Automatic detection missed Windows-1251");
    ru.AppendText(1, "!");
    action("save");
    std::ifstream ruFile(cyrillic, std::ios::binary);
    check(std::string(std::istreambuf_iterator<char>(ruFile), {}) == encoded + "!", "Saving lost the detected Windows-1251 code page");
    action("close");

    auto japanese = root / "japanese.dat";
    std::ofstream(japanese, std::ios::binary) << "\x93\xfa\x96\x7b";
    open(app, japanese);
    g_idle_add(+[](gpointer) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next)
        {
            if (!GTK_IS_DIALOG(item->data) || !gtk_widget_get_visible(GTK_WIDGET(item->data))) continue;
            auto* choices = GTK_COMBO_BOX(childOfType(GTK_WIDGET(item->data), GTK_TYPE_COMBO_BOX));
            auto* model = gtk_combo_box_get_model(choices);
            GtkTreeIter row;
            if (gtk_tree_model_get_iter_first(model, &row))
                do
                {
                    char* name = nullptr;
                    gtk_tree_model_get(model, &row, 0, &name, -1);
                    bool found = g_strcmp0(name, "CP932") == 0;
                    g_free(name);
                    if (found) { gtk_combo_box_set_active_iter(choices, &row); break; }
                } while (gtk_tree_model_iter_next(model, &row));
            gtk_dialog_response(GTK_DIALOG(item->data), GTK_RESPONSE_ACCEPT);
        }
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }, nullptr);
    action("reload-as");
    auto jp = editor(book);
    check(jp.StringOfRange({0, jp.Length()}) == "日本", "Reload with CP932 failed to decode multibyte Japanese");
    jp.AppendText(3, "語");
    action("save");
    std::ifstream jpFile(japanese, std::ios::binary);
    check(std::string(std::istreambuf_iterator<char>(jpFile), {}) == "\x93\xfa\x96\x7b\x8c\xea",
          "Saving a Japanese document changed its code page");
    action("close");

    auto legacy = root / "notes.txt";
    std::ofstream(root / ".editorconfig", std::ios::app)
        << "[*.txt]\ncharset = latin1\ntrim_trailing_whitespace = true\ninsert_final_newline = true\n";
    std::ofstream(legacy, std::ios::binary) << "caf\xe9";
    open(app, legacy);
    auto note = editor(book);
    check(note.Length() == 5, "EditorConfig Latin-1 text was not decoded to UTF-8");
    note.SetText("café  \nsecond\t");
    action("save");
    auto buffer = [&] { return std::string(static_cast<const char*>(note.CharacterPointer()), note.Length()); };
    check(buffer() == "café\nsecond\n" && !note.Modify(), "Save did not apply EditorConfig formatting");
    std::ifstream legacyFile(legacy, std::ios::binary);
    std::string legacyBytes{std::istreambuf_iterator<char>(legacyFile), {}};
    check(legacyBytes == "caf\xe9\nsecond\n", "Save changed the Latin-1 encoding");
    waitFor([&] { return g_action_group_get_action_enabled(G_ACTION_GROUP(frame), "undo"); }, "Undo did not become available");
    action("undo");
    check(buffer() == "café  \nsecond\t", "Undo did not reverse the save-time formatting together");
    action("redo");
    g_idle_add([](gpointer) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next)
        {
            if (!GTK_IS_DIALOG(item->data) || !gtk_widget_get_visible(GTK_WIDGET(item->data)))
                continue;
            auto* dialog = GTK_DIALOG(item->data);
            auto* grid = GTK_GRID(childOfType(gtk_dialog_get_content_area(dialog), GTK_TYPE_GRID));
            if (grid)
            {
                gtk_spin_button_set_value(GTK_SPIN_BUTTON(gtk_grid_get_child_at(grid, 1, 2)), 8);
                gtk_spin_button_set_value(GTK_SPIN_BUTTON(gtk_grid_get_child_at(grid, 1, 3)), 2);
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(gtk_grid_get_child_at(grid, 0, 4)), TRUE);
                auto* encoding = GTK_COMBO_BOX(gtk_grid_get_child_at(grid, 1, 0));
                gtk_combo_box_set_active(encoding, 1); // UTF-8 BOM
                auto* eol = GTK_COMBO_BOX(gtk_grid_get_child_at(grid, 1, 1));
                gtk_combo_box_set_active(eol, 1); // CRLF
                gtk_dialog_response(dialog, GTK_RESPONSE_ACCEPT);
            }
        }
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }, nullptr);
    action("document-format");
    check(note.TabWidth() == 8 && note.Indent() == 2 && note.UseTabs(), "Document indentation choices were lost");
    check(note.EOLMode() == Scintilla::EndOfLine::CrLf && buffer() == "café\r\nsecond\r\n",
          "Document Format did not convert existing line endings");
    action("save");
    std::ifstream converted(legacy, std::ios::binary);
    std::string convertedBytes{std::istreambuf_iterator<char>(converted), {}};
    check(convertedBytes == "\xef\xbb\xbf" "café\r\nsecond\r\n", "Document Format did not save the selected encoding");
    action("replace");
    auto* page = gtk_notebook_get_nth_page(book, gtk_notebook_get_current_page(book));
    auto* query = GTK_ENTRY(childOfType(page, GTK_TYPE_SEARCH_ENTRY));
    auto* expression = GTK_TOGGLE_BUTTON(childOfType(page, GTK_TYPE_CHECK_BUTTON, "regex"));
    auto* replacement = GTK_ENTRY(childOfType(page, GTK_TYPE_ENTRY, "replacement"));
    check(query && expression && replacement, "Search controls missing");
    gtk_toggle_button_set_active(expression, TRUE);
    gtk_entry_set_text(query, "(c)(afé)");
    gtk_entry_set_text(replacement, "\\2\\1");
    action("replace-all");
    check(buffer() == "aféc\r\nsecond\r\n", "Regex replacement lost capture groups");
    note.Undo();
    gtk_entry_set_text(replacement, R"(\2\x21\d063\b00100001\o077\u002B\1)");
    action("replace-all");
    check(buffer() == "afé!?!?+c\r\nsecond\r\n", "Regex replacement did not expand Windows byte escapes alongside captured groups");
    note.Undo();
    gtk_entry_set_text(query, "^");
    gtk_entry_set_text(replacement, ">");
    action("replace-all");
    check(buffer() == ">café\r\n>second\r\n>", "Zero-width regex replacement missed a line boundary");
    note.Undo();
    gtk_entry_set_text(query, "(");
    action("find-next");
    auto* message = GTK_LABEL(childOfType(page, GTK_TYPE_LABEL, "search-status"));
    check(g_str_equal(gtk_label_get_text(message), "Invalid regular expression"), "Invalid regex was not reported");
    note.SetSel(0, note.LineEndPosition(1));
    auto* documentStatus = GTK_LABEL(childOfType(page, GTK_TYPE_LABEL, "document-status"));
    waitFor([&] { return std::string_view(gtk_label_get_text(documentStatus)).find("bytes on 2 lines") != std::string_view::npos; },
            "Document status did not show the selected line count");
    action("line-ends");
    check(note.Selections() == 2 && note.SelectionNCaret(0) == note.LineEndPosition(0) &&
          note.SelectionNCaret(1) == note.LineEndPosition(1), "Line-end editing placed the wrong carets");
    waitFor([&] { return std::string_view(gtk_label_get_text(documentStatus)).find("2 selections") != std::string_view::npos; },
            "Document status did not report both edit carets");
    note.SetSel(0, 0);
    note.InsertText(0, " \t\r\n\r\n");
    action("remove-empty");
    check(buffer() == "café\r\nsecond\r\n", "Blank-line removal damaged surrounding text or line endings");
    note.Undo();
    check(buffer().starts_with(" \t\r\n\r\n"), "Blank lines were not restored with one undo");
    note.Undo();
    action("close");

    auto* setup = Preferences::get().pageSetup();
    gtk_page_setup_set_orientation(setup, GTK_PAGE_ORIENTATION_LANDSCAPE);
    gtk_page_setup_set_left_margin(setup, 23.0, GTK_UNIT_MM);
    Preferences::get().setPageSetup(setup);
    g_object_unref(setup);
    setup = Preferences::get().pageSetup();
    check(gtk_page_setup_get_orientation(setup) == GTK_PAGE_ORIENTATION_LANDSCAPE &&
          gtk_page_setup_get_left_margin(setup, GTK_UNIT_MM) == 23.0, "Page setup did not retain orientation and margin");
    g_object_unref(setup);
    auto pdf = home / "source.pdf";
    check(printDocument(frame, sci, "sample", pdf.c_str(), nullptr) == GTK_PRINT_OPERATION_RESULT_APPLY &&
          fs::file_size(pdf) > 500, "Scintilla PDF output failed");

    sci.SetText("before SELECTED after");
    sci.SetSel(15, 7);
    check(printDocument(frame, sci, "selection", pdf.c_str(), nullptr) == GTK_PRINT_OPERATION_RESULT_APPLY,
          "Printing a partial-line selection failed");
    if (auto* extractor = g_find_program_in_path("pdftotext"))
    {
        gchar* args[] = {extractor, const_cast<char*>(pdf.c_str()), const_cast<char*>("-"), nullptr};
        gchar* output = nullptr;
        int status = 0;
        check(g_spawn_sync(nullptr, args, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, &output, nullptr, &status, nullptr) &&
              status == 0 && std::string_view(output).find("SELECTED") != std::string_view::npos &&
              std::string_view(output).find("before") == std::string_view::npos &&
              std::string_view(output).find("after") == std::string_view::npos, "Selection PDF contained unselected text");
        g_free(output);
        g_free(extractor);
    }
    sci.SetText("unsaved recovery text");
    waitFor([] { return !readDrafts().empty(); }, "Automatic snapshot was not written", 9);
    auto drafts = readDrafts();
    check(drafts.size() == 1 && drafts.front().text == "unsaved recovery text", "Snapshot content incorrect");
    gtk_widget_destroy(GTK_WIDGET(frame));
    g_object_unref(app);
    std::ofstream(source) << "externally changed\n";
    std::error_code executableError;
    auto exe = executablePath(executableError).string();
    check(!executableError, "Could not locate the regression executable");
    gchar* args[] = {exe.data(), const_cast<gchar*>("--recover"), nullptr};
    int status;
    check(g_spawn_sync(nullptr, args, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, nullptr, &status, nullptr) &&
          status == 0, "Restoring drafts in a fresh process failed");
}

std::vector<GtkButton*> workspaceButtons(GtkWidget* pane)
{
    auto* headers = childOfType(pane, GTK_TYPE_BOX, "workspace-folders");
    check(headers, "Missing workspace headers");
    std::vector<GtkButton*> buttons;
    auto* children = gtk_container_get_children(GTK_CONTAINER(headers));
    for (auto* child = children; child; child = child->next)
        buttons.push_back(GTK_BUTTON(child->data));
    g_list_free(children);
    return buttons;
}

void checkSession(bool restart)
{
    auto* app = createRevPadApplication();
    g_application_set_flags(G_APPLICATION(app), static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE));
    check(g_application_register(G_APPLICATION(app), nullptr, nullptr), "Could not register session application");
    if (restart)
    {
        g_application_activate(G_APPLICATION(app));
        auto* frame = gtk_application_get_active_window(app);
        auto* book = GTK_NOTEBOOK(childOfType(GTK_WIDGET(frame), GTK_TYPE_NOTEBOOK));
        check(gtk_notebook_get_n_pages(book) == 3 && gtk_notebook_get_current_page(book) == 0,
              "Session lost tab order or active document");
        auto* workspace = GTK_WIDGET(g_object_get_data(G_OBJECT(frame), "workspace-pane"));
        gint width, height;
        gtk_window_get_default_size(frame, &width, &height);
        check(width == 900 && height == 600 && gtk_paned_get_position(GTK_PANED(gtk_widget_get_parent(workspace))) == 280,
              "Window dimensions or workspace divider were not restored");
        auto* folder = workspaceFolder(workspace);
        auto* expected = g_file_new_for_path(fs::path(g_get_user_config_dir()).parent_path().c_str());
        check(folder && g_file_equal(folder, expected) && gtk_widget_get_visible(workspace),
              "Session lost the workspace folder");
        g_object_unref(expected);
        check(workspaceButtons(workspace).size() == 2, "Startup lost a folded workspace");
        check(!gtk_widget_get_mapped(childOfType(workspace, GTK_TYPE_STACK)), "Startup unfolded the active workspace");
        gtk_button_clicked(workspaceButtons(workspace).back());
        check(gtk_widget_get_visible(gtk_widget_get_parent(childOfType(workspace, GTK_TYPE_STACK))),
              "Clicking the active workspace failed to expand it");
        check(!editor(book).FoldExpanded(1) && editor(book).ScrollWidth() == 6200, "Session lost fold state or horizontal scroll width");
        check(editor(book).Anchor() == 6 && editor(book).CurrentPos() == 2, "Session lost the selected range");
        auto action = [&](const char* command) { g_action_group_activate_action(G_ACTION_GROUP(frame), command, nullptr); };
        gtk_notebook_set_current_page(book, 2);
        auto changed = editor(book);
        check(!changed.CanUndo() && !changed.CanRedo() && changed.StringOfRange({0, changed.Length()}) == "edited outside",
              "An externally replaced document inherited stale undo history");
        action("close");
        gtk_notebook_set_current_page(book, 0);
        auto savedEditor = editor(book);
        check(!savedEditor.Modify() && savedEditor.CanUndo() && savedEditor.CanRedo(), "Saved file lost undo or redo at its save point");
        action("redo");
        check(savedEditor.StringOfRange({0, 7}) == "// redo", "Restored redo inserted the wrong bytes");
        action("undo");
        check(!savedEditor.Modify(), "Restored undo did not return to the saved state");
        gtk_notebook_set_current_page(book, 1);
        auto restored = editor(book);
        check(restored.Modify() && restored.StringOfRange({0, restored.Length()}) == "second edited document\n",
              "Session did not restore the modified buffer");
        restored.Undo();
        check(!restored.Modify() && restored.StringOfRange({0, restored.Length()}) == "second document\n",
              "Restored draft could not undo to its on-disk contents");
        restored.Redo();
        check(restored.Modify(), "Restored draft redo failed");
        std::string diskText;
        std::getline(std::ifstream(fs::path(g_get_user_config_dir()).parent_path() / "two.txt"), diskText);
        check(diskText == "second document", "Exit draft overwrote the source file");
        action("save");
        gtk_notebook_set_current_page(book, 0);
        action("close-all");
        check(gtk_application_get_active_window(app) == frame && gtk_notebook_get_n_pages(book) == 1 &&
              editor(book).Length() == 0, "Close All did not leave an empty editor");
        action("reopen");
        check(editor(book).StringOfRange({0, 6}) == "second", "Last document from Close All could not be reopened");
        action("close-others");
        action("close");
        check(gtk_notebook_get_n_pages(book) == 1 && editor(book).Length() == 0,
              "Closing the last document did not leave an empty editor");
        auto title = [&] { return std::string(gtk_window_get_title(frame)); };
        check(title().find("Untitled 1") != std::string::npos, "Closing the last file did not reset untitled numbering");
        auto* blank = gtk_notebook_get_nth_page(book, 0);
        g_object_ref(blank);
        action("close");
        action("close");
        check(gtk_notebook_get_n_pages(book) == 1 && gtk_notebook_get_nth_page(book, 0) == blank,
              "Close replaced the only pristine untitled tab");
        action("new");
        check(gtk_notebook_get_n_pages(book) == 2 && title().find("Untitled 2") != std::string::npos,
              "New did not create the next numbered tab");
        g_object_unref(blank);
        gtk_widget_destroy(GTK_WIDGET(frame));
    }
    else
    {
        fs::path root = fs::path(g_get_user_config_dir()).parent_path();
        auto first = root / "one.cpp", second = root / "two.txt";
        std::ofstream(first) << "void first() {\n    int value;\n}\n";
        std::ofstream(second) << "second document\n";
        open(app, first);
        open(app, second);
        auto* openFrame = gtk_application_get_active_window(app);
        auto* initialPane = GTK_WIDGET(g_object_get_data(G_OBJECT(openFrame), "workspace-pane"));
        check(!workspaceFolder(initialPane), "Opening a file on first launch inferred a workspace folder");
        editor(GTK_NOTEBOOK(childOfType(GTK_WIDGET(openFrame), GTK_TYPE_NOTEBOOK))).InsertText(6, " edited");
        auto external = root / "changed.txt";
        std::ofstream(external) << "before";
        open(app, external);
        auto changed = editor(GTK_NOTEBOOK(childOfType(GTK_WIDGET(openFrame), GTK_TYPE_NOTEBOOK)));
        changed.InsertText(0, "edit to ");
        g_action_group_activate_action(G_ACTION_GROUP(openFrame), "save", nullptr);
        auto older = root / "pinned workspace";
        fs::create_directory(older);
        open(app, older);
        auto& prefs = Preferences::get();
        prefs.setPinned("folders", prefs.lastFolder(), true);
        open(app, root);
        open(app, older);
        check(workspaceButtons(initialPane).size() == 2, "Reopening a workspace added a duplicate");
        gtk_button_clicked(workspaceButtons(initialPane).front());
        auto* expectedRoot = g_file_new_for_path(root.c_str());
        check(g_file_equal(workspaceFolder(initialPane), expectedRoot), "Header activation did not switch roots");
        g_object_unref(expectedRoot);
        gtk_button_clicked(workspaceButtons(initialPane).back());
        check(!gtk_widget_get_visible(gtk_widget_get_parent(childOfType(initialPane, GTK_TYPE_STACK))),
              "Folding the active header left the file views visible");
        open(app, first);
        auto* frame = gtk_application_get_active_window(app);
        auto* book = GTK_NOTEBOOK(childOfType(GTK_WIDGET(frame), GTK_TYPE_NOTEBOOK));
        auto view = editor(book);
        view.InsertText(0, "// saved\n");
        g_action_group_activate_action(G_ACTION_GROUP(frame), "save", nullptr);
        view.BeginUndoAction();
        view.InsertText(0, "redo\n");
        view.InsertText(0, "// ");
        view.EndUndoAction();
        view.Undo();
        view.Colourise(0, -1);
        view.FoldLine(1, Scintilla::FoldAction::Contract);
        view.SetScrollWidth(6200);
        view.SetSel(6, 2);
        g_action_group_activate_action(G_ACTION_GROUP(frame), "restore-on-start", nullptr);
        auto* workspace = GTK_WIDGET(g_object_get_data(G_OBJECT(frame), "workspace-pane"));
        gtk_paned_set_position(GTK_PANED(gtk_widget_get_parent(workspace)), 280);
        gtk_window_resize(frame, 900, 600);
        // Allocations include client-side decorations on Wayland; compare the content size.
        waitFor([&] {
            gint width = 0, height = 0;
            gtk_window_get_size(frame, &width, &height);
            return width == 900 && height == 600;
        }, "Session window did not resize");
        gtk_window_close(frame);
        waitFor([&] { return gtk_application_get_active_window(app) == nullptr; }, "Session window did not close");
        std::ofstream(external) << "edited outside";
        std::error_code executableError;
        auto exe = executablePath(executableError).string();
        check(!executableError, "Could not locate the regression executable");
        gchar* args[] = {exe.data(), const_cast<gchar*>("--session-restart"), nullptr};
        int status = 0;
        check(g_spawn_sync(nullptr, args, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, nullptr, &status, nullptr) &&
              status == 0, "Session restoration in a fresh process failed");

        auto removed = root / "removed workspace";
        fs::create_directory(removed);
        auto* directory = g_file_new_for_path(removed.c_str());
        auto folders = prefs.workspaceFolders();
        auto* uri = g_file_get_uri(directory);
        folders.push_back(uri);
        g_free(uri);
        prefs.setWorkspaceFolders(folders);
        prefs.remember("folders", directory);
        g_object_unref(directory);
        fs::remove(removed);
        args[1] = const_cast<gchar*>("--missing-workspace");
        check(g_spawn_sync(nullptr, args, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, nullptr, &status, nullptr) &&
              status == 0, "Startup chose a substitute for the missing workspace");
    }
    g_object_unref(app);
}

void checkCommandLine(const fs::path& home)
{
    auto* app = createRevPadApplication();
    check(g_application_register(G_APPLICATION(app), nullptr, nullptr) && !g_application_get_is_remote(G_APPLICATION(app)),
          "Could not register the test editor on the private session bus");
    std::error_code executableError;
    auto exe = executablePath(executableError).parent_path() / "revpad";
    check(!executableError, "Could not locate the regression executable");
    auto* launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_NONE);
    g_subprocess_launcher_set_cwd(launcher, home.c_str());
    std::ofstream(home / "with spaces.cpp") << "first\nsecond\nthird";
    std::ofstream(home / "-dash.txt") << "a\nb";
    auto invoke = [&](const char* first, const char* second, const char* third, int expected) {
        auto* child = g_subprocess_launcher_spawn(launcher, nullptr, exe.c_str(), first, second, third, nullptr);
        check(child, "Could not launch the RevPad binary");
        int status = -1;
        g_subprocess_wait_async(child, nullptr, +[](GObject* object, GAsyncResult* result, gpointer data) {
            auto* process = G_SUBPROCESS(object);
            g_subprocess_wait_finish(process, result, nullptr);
            *static_cast<int*>(data) = g_subprocess_get_if_exited(process) ? g_subprocess_get_exit_status(process) : 255;
        }, &status);
        waitFor([&] { return status >= 0; }, "Secondary RevPad invocation did not exit");
        if (status != expected) std::cerr << first << " returned " << status << ", expected " << expected << "\n";
        check(status == expected, "Unexpected RevPad command-line exit status");
        g_object_unref(child);
    };
    invoke("/path:with spaces.cpp", "/line:2", nullptr, 0);
    auto* frame = gtk_application_get_active_window(app);
    check(frame, "Secondary invocation did not open a file");
    auto* book = GTK_NOTEBOOK(childOfType(GTK_WIDGET(frame), GTK_TYPE_NOTEBOOK));
    auto source = editor(book);
    check(source.StringOfRange({0, 5}) == "first" && source.CurrentPos() == source.PositionFromLine(1),
          "Windows command-line arguments lost the caller's directory or line");
    invoke("--line=99", "with spaces.cpp", nullptr, 0);
    check(gtk_notebook_get_n_pages(book) == 1 && source.CurrentPos() == source.PositionFromLine(2),
          "Repeated invocation did not reuse the tab and clamp the requested line");
    invoke("--line=2", "--", "-dash.txt", 0);
    check(gtk_notebook_get_n_pages(book) == 2 && editor(book).CurrentPos() == 2,
          "End-of-options marker did not preserve the dash-prefixed path");
    auto respondToCreate = [](int response) {
        g_timeout_add(10, +[](gpointer data) -> gboolean {
            auto* windows = gtk_window_list_toplevels();
            bool found = false;
            for (auto* item = windows; item; item = item->next)
                if (GTK_IS_MESSAGE_DIALOG(item->data) && gtk_widget_get_visible(GTK_WIDGET(item->data)))
                {
                    gtk_dialog_response(GTK_DIALOG(item->data), GPOINTER_TO_INT(data));
                    found = true;
                    break;
                }
            g_list_free(windows);
            return found ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
        }, GINT_TO_POINTER(response));
    };
    respondToCreate(GTK_RESPONSE_CANCEL);
    invoke("new.txt", nullptr, nullptr, 0);
    check(!fs::exists(home / "new.txt") && gtk_notebook_get_n_pages(book) == 2, "Cancelling file creation changed the workspace");
    respondToCreate(GTK_RESPONSE_ACCEPT);
    invoke("new.txt", nullptr, nullptr, 0);
    check(fs::is_regular_file(home / "new.txt") && gtk_notebook_get_n_pages(book) == 3, "Confirmed file creation failed");
    invoke("/NewIfMissing", "pending.cpp", nullptr, 0);
    check(!fs::exists(home / "pending.cpp") && gtk_notebook_get_n_pages(book) == 4 &&
          editor(book).Lexer() == 3 && std::string_view(gtk_window_get_title(frame)).find("pending.cpp") != std::string_view::npos,
          "Opening a missing file as a new document did not create a named unsaved C++ tab");
    invoke("--newifmissing", "pending.cpp", nullptr, 0);
    check(gtk_notebook_get_n_pages(book) == 4 && !fs::exists(home / "pending.cpp"), "Repeated invocation duplicated a pending tab");
    bool offeredName = false;
    g_idle_add(+[](gpointer data) -> gboolean {
        auto* windows = gtk_window_list_toplevels();
        for (auto* item = windows; item; item = item->next)
        {
            if (!GTK_IS_FILE_CHOOSER_DIALOG(item->data)) continue;
            auto* name = gtk_file_chooser_get_current_name(GTK_FILE_CHOOSER(item->data));
            *static_cast<bool*>(data) = g_strcmp0(name, "pending.cpp") == 0;
            g_free(name);
            gtk_dialog_response(GTK_DIALOG(item->data), GTK_RESPONSE_CANCEL);
        }
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }, &offeredName);
    g_action_group_activate_action(G_ACTION_GROUP(frame), "save", nullptr);
    check(offeredName && !fs::exists(home / "pending.cpp"), "First save did not offer the pending filename");
    std::ofstream(home / "wait-a.txt") << "first waiter";
    std::ofstream(home / "wait-b.txt") << "second waiter";
    auto* waiting = g_subprocess_launcher_spawn(launcher, nullptr, exe.c_str(), "/Wait", "wait-a.txt", "wait-b.txt", nullptr);
    check(waiting, "Could not launch the waiting editor client");
    bool released = false;
    g_subprocess_wait_check_async(waiting, nullptr, +[](GObject* object, GAsyncResult* result, gpointer data) {
        *static_cast<bool*>(data) = g_subprocess_wait_check_finish(G_SUBPROCESS(object), result, nullptr);
    }, &released);
    waitFor([&] { return gtk_notebook_get_n_pages(book) == 6; }, "Waiting invocation did not open both files");
    g_action_group_activate_action(G_ACTION_GROUP(frame), "close", nullptr);
    invoke("--line=1", "wait-a.txt", nullptr, 0);
    check(!released, "Launcher returned before the last requested tab closed");
    g_action_group_activate_action(G_ACTION_GROUP(frame), "close", nullptr);
    waitFor([&] { return released; }, "Closing the last requested tab did not release its caller");
    g_object_unref(waiting);
    invoke("--line=0", "with spaces.cpp", nullptr, 2);
    gtk_widget_destroy(GTK_WIDGET(frame));
    g_object_unref(launcher);
    g_object_unref(app);
}

void checkRecovery()
{
    auto* restored = createRevPadApplication();
    g_application_set_flags(G_APPLICATION(restored), static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE));
    check(g_application_register(G_APPLICATION(restored), nullptr, nullptr), "Could not register recovery application");
    g_application_activate(G_APPLICATION(restored));
    auto* frame = gtk_application_get_active_window(restored);
    auto* book = GTK_NOTEBOOK(childOfType(GTK_WIDGET(frame), GTK_TYPE_NOTEBOOK));
    auto recovered = editor(book);
    check(recovered.IndentationGuides() == Scintilla::IndentView::None, "Indentation guide visibility did not persist");
    check(recovered.WrapIndentMode() == Scintilla::WrapIndentMode::Indent, "Wrap indentation did not persist");
    check(recovered.EdgeColumn() == 88 && recovered.EdgeMode() == Scintilla::EdgeVisualStyle::Line,
          "Right margin did not survive restart");
    check(recovered.FontQuality() == Scintilla::FontQuality::QualityLcdOptimized, "Font smoothing did not persist across restart");
    check(recovered.StyleGetFont(0) == "DejaVu Sans Mono" && recovered.StyleGetSizeFractional(0) == 1200,
          "Editor font did not persist across restart");
    check(recovered.Modify() && recovered.Length() == 21 && std::string(gtk_window_get_title(frame)).find("Recovered") != std::string::npos,
        "Recovery did not detach from an externally changed file");
    gtk_widget_destroy(GTK_WIDGET(frame));
    g_object_unref(restored);
}
}

int main(int argc, char** argv)
{
    try
    {
        if (argc == 2 && std::string_view(argv[1]) == "--recover")
        {
            gtk_init(nullptr, nullptr);
            checkRecovery();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--missing-workspace")
        {
            gtk_init(nullptr, nullptr);
            auto* app = createRevPadApplication();
            g_application_set_flags(G_APPLICATION(app), G_APPLICATION_NON_UNIQUE);
            check(g_application_register(G_APPLICATION(app), nullptr, nullptr), "Could not register startup test");
            g_application_activate(G_APPLICATION(app));
            auto* frame = gtk_application_get_active_window(app);
            auto* pane = GTK_WIDGET(g_object_get_data(G_OBJECT(frame), "workspace-pane"));
            check(workspaceButtons(pane).size() == 2 && Preferences::get().workspaceFolders().size() == 2,
                  "Missing workspace was not pruned while retaining the two existing folders");
            check(!workspaceFolder(pane), "Missing last folder fell back to the session, pinned folder, or current directory");
            gtk_widget_destroy(GTK_WIDGET(frame));
            g_object_unref(app);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--session-restart")
        {
            gtk_init(nullptr, nullptr);
            checkSession(true);
            return 0;
        }
        Fixture fixture;
        if (!gtk_init_check(nullptr, nullptr))
        {
            std::cerr << "A GTK display is required (Xvfb or a headless Wayland compositor such as Mutter).\n";
            return 77;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--review")
            checkReview(fixture.home);
        else if (argc == 2 && std::string_view(argv[1]) == "--projects")
            checkProjectTools(fixture.home);
        else if (argc == 2 && std::string_view(argv[1]) == "--command-line")
            checkCommandLine(fixture.home);
        else if (argc == 2 && std::string_view(argv[1]) == "--session")
            checkSession(false);
        else
            run(fixture.home);
        std::cout << "GTK editor regression checks passed\n";
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
