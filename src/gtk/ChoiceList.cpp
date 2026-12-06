#include "ChoiceList.h"

static void createSearchList(GtkWidget* dialog, const char* prompt, GtkWidget*& query, GtkWidget*& list)
{
    gtk_window_set_default_size(GTK_WINDOW(dialog), 560, 420);
    auto* box = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    query = gtk_search_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(query), prompt);
    gtk_container_add(GTK_CONTAINER(box), query);
    list = gtk_list_box_new();
    auto* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_container_add(GTK_CONTAINER(scroll), list);
    gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);
    gtk_list_box_set_filter_func(GTK_LIST_BOX(list), +[](GtkListBoxRow* row, gpointer data) -> gboolean {
        auto* text = static_cast<const char*>(g_object_get_data(G_OBJECT(row), "search-text"));
        return g_str_match_string(gtk_entry_get_text(GTK_ENTRY(data)), text, TRUE);
    }, query, nullptr);
    g_signal_connect(query, "changed", G_CALLBACK(+[](GtkEntry*, gpointer data) {
        auto* list = GTK_LIST_BOX(data);
        gtk_list_box_invalidate_filter(list);
        for (int i = 0; auto* row = gtk_list_box_get_row_at_index(list, i); ++i)
            if (gtk_widget_get_child_visible(GTK_WIDGET(row)))
            {
                gtk_list_box_select_row(list, row);
                break;
            }
    }), list);
}

int chooseRow(GtkWindow* parent, const char* title, const char* prompt, const char* accept,
              const std::vector<ChoiceRow>& rows, int initial)
{
    auto* dialog = gtk_dialog_new_with_buttons(title, parent, GTK_DIALOG_MODAL,
        "_Cancel", GTK_RESPONSE_CANCEL, accept, GTK_RESPONSE_ACCEPT, nullptr);
    GtkWidget *query, *list;
    createSearchList(dialog, prompt, query, list);
    for (const auto& choice : rows)
    {
        auto* row = gtk_list_box_row_new();
        auto* text = g_strdup((choice.title + " " + choice.detail).c_str());
        g_object_set_data_full(G_OBJECT(row), "search-text", text, g_free);
        auto* items = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_container_set_border_width(GTK_CONTAINER(items), 4);
        gtk_container_add(GTK_CONTAINER(items), gtk_label_new(choice.title.c_str()));
        auto* detail = gtk_label_new(choice.detail.c_str());
        gtk_label_set_ellipsize(GTK_LABEL(detail), PANGO_ELLIPSIZE_MIDDLE);
        gtk_label_set_xalign(GTK_LABEL(detail), 1);
        gtk_widget_set_tooltip_text(row, choice.detail.c_str());
        gtk_box_pack_end(GTK_BOX(items), detail, TRUE, TRUE, 0);
        gtk_container_add(GTK_CONTAINER(row), items);
        gtk_container_add(GTK_CONTAINER(list), row);
    }
    g_signal_connect(query, "activate", G_CALLBACK(+[](GtkEntry*, gpointer d) {
        gtk_dialog_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    }), dialog);
    g_signal_connect(list, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow*, gpointer d) {
        gtk_dialog_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    }), dialog);
    gtk_widget_show_all(dialog);
    gtk_list_box_select_row(GTK_LIST_BOX(list), gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), initial));
    gtk_widget_grab_focus(query);
    int selected = -1;
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT)
        if (auto* row = gtk_list_box_get_selected_row(GTK_LIST_BOX(list)); row && gtk_widget_get_child_visible(GTK_WIDGET(row)))
            selected = gtk_list_box_row_get_index(row);
    gtk_widget_destroy(dialog);
    return selected;
}

void showSwitchList(GtkWindow* parent, const std::vector<ChoiceRow>& options)
{
    auto* dialog = gtk_dialog_new_with_buttons("Preferences", parent, GTK_DIALOG_MODAL,
        "_Close", GTK_RESPONSE_CLOSE, nullptr);
    gtk_widget_insert_action_group(dialog, "win", G_ACTION_GROUP(parent));
    GtkWidget *query, *list;
    createSearchList(dialog, "Find a setting", query, list);
    auto* empty = gtk_label_new("No matching settings");
    gtk_widget_show(empty);
    gtk_list_box_set_placeholder(GTK_LIST_BOX(list), empty);
    for (const auto& option : options)
    {
        auto* row = gtk_list_box_row_new();
        g_object_set_data_full(G_OBJECT(row), "search-text", g_strdup(option.title.c_str()), g_free);
        auto* button = gtk_check_button_new_with_label(option.title.c_str());
        gtk_container_set_border_width(GTK_CONTAINER(row), 4);
        gtk_actionable_set_action_name(GTK_ACTIONABLE(button), option.detail.c_str());
        gtk_container_add(GTK_CONTAINER(row), button);
        gtk_container_add(GTK_CONTAINER(list), row);
    }
    g_signal_connect(list, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, gpointer) {
        gtk_button_clicked(GTK_BUTTON(gtk_bin_get_child(GTK_BIN(row))));
    }), nullptr);
    g_signal_connect(query, "activate", G_CALLBACK(+[](GtkEntry*, gpointer data) {
        auto* list = GTK_LIST_BOX(data);
        auto* row = gtk_list_box_get_selected_row(list);
        if (row && gtk_widget_get_child_visible(GTK_WIDGET(row)))
            g_signal_emit_by_name(list, "row-activated", row);
    }), list);
    gtk_widget_show_all(dialog);
    gtk_list_box_select_row(GTK_LIST_BOX(list), gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), 0));
    gtk_widget_grab_focus(query);
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}
