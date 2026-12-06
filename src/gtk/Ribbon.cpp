#include "Ribbon.h"
#include "ChoiceList.h"
#include "Launch.h"
#include "Preferences.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>

extern "C" void revpad_ribbon_register_resource();

namespace
{
struct Command
{
    const char* action;
    const char* title;
    const char* keys;
    const char* tab{};
    const char* group{};
    const char* icon{}; // Group commands without an icon appear in the caption menu.
    const char* shortTitle{};
};

constexpr Command commands[] = {
    {"recent-files", "Open Recent", "<Primary>r", "Main", "File", "OpenRecentL.png"},
    {"open-folder", "Open Folder", "<Primary><Shift>o", "Main", "File", "folder-open"},
    {"open", "Open", "<Primary>o", "Main", "File", "OpenL.png"},
    {"save", "Save", "<Primary>s", "Main", "File", "SaveL.png"},
    {"new", "New", "<Primary>n|<Primary>t", "Main", "File"},
    {"new-defaults", "New Document Defaults", "<Primary><Alt>n", "Main", "File"},
    {"reopen", "Reopen Closed Tab", "<Primary><Shift>t", "Main", "File"},
    {"reload", "Reload", "F5", "Main", "File"},
    {"recent-folders", "Recent Folders", "<Primary><Alt>f", "Main", "File"},
    {"follow-file", "Follow File", "<Primary><Alt>w", "Main", "File"},
    {"read-only", "Read-only", "<Alt><Shift>y", "Main", "File"},
    {"review", "Code Review", "<Primary><Alt>g", "Main", "Review", "FindNextSelL.png"},
    {"build-project", "Build Project", "F7", "Main", "Review"},
    {"dependencies", "File Dependencies", "F8", "Main", "Review", "DependenciesL.png"},
    {"show-git-changes", "Show Git Changes", "<Primary><Alt><Shift>g", "Main", "Git Changes", "GitChangesL.png"},
    {"next-change", "Next Change", "F9", "Main", "Git Changes", "NextL.png", "Next Change"},
    {"previous-change", "Previous Change", "F10", "Main", "Git Changes", "PrevL.png", "Previous Change"},
    {"next-changed-file", "Next Changed File", "<Shift>F9", "Main", "Git Changes"},
    {"previous-changed-file", "Previous Changed File", "<Shift>F10", "Main", "Git Changes"},
    {"paste", "Paste", "<Shift>Insert", "Main", "Clipboard", "Paste.png"},
    {"copy", "Copy", "<Primary>Insert", "Main", "Clipboard", "Copy.png"},
    {"cut", "Cut", "<Shift>Delete", "Main", "Clipboard", "Cut.png"},
    {"paste-history", "Clipboard History", "<Primary><Shift>v", "Main", "Clipboard"},
    {"undo", "Undo", "<Primary>z|<Alt>BackSpace", "Main", "Undo", "UndoL.png"},
    {"redo", "Redo", "<Primary>y|<Primary><Shift>z", "Main", "Undo", "RedoL.png"},
    {"find", "Find", "<Primary>f", "Main", "Find", "FindReplaceL.png", "Find / Replace"},
    {"find-next", "Next Match", "F3", "Main", "Find", "FindNextL.png"},
    {"find-previous", "Previous Match", "<Shift>F3", "Main", "Find", "FindPrevL.png"},
    {"find-selected-next", "Next Selected Text", "<Primary>F3", "Main", "Find", "FindNextSelL.png", "Next Selected"},
    {"regex-capture", "Capture Regex", "<Primary><Alt>x", "Main", "Find"},
#ifdef __APPLE__
    {"replace", "Replace", "<Primary><Shift>h", "Main", "Find"},
#else
    {"replace", "Replace", "<Primary>h", "Main", "Find"},
#endif
    {"find-file", "Find File by Name", "<Primary><Alt>i", "Main", "Find"},
    {"find-folder", "Find in Folder", "<Primary><Shift>f", "Main", "Find"},
    {"definition", "Definition", "F12|F2", "Main", "Find"},
    {"references", "References", "<Shift>F12", "Main", "Find"},
    {"peek", "Peek Definition", "<Alt>F12", "Main", "Find"},
    {"tab-list", "Open Tabs", "<Alt>w", "Main", "Go To", "TabListL.png"},
    {"goto", "Go to Line", "<Primary>g", "Main", "Go To", "GotoLineL.png", "Line"},
    {"back", "Navigate Back", "<Alt>Left", "Main", "Go To", "PrevL.png", "Back"},
    {"forward", "Navigate Forward", "<Alt>Right", "Main", "Go To", "NextL.png", "Forward"},
    {"bookmark", "Toggle Bookmark", "<Primary>m", "Main", "Bookmarks", "BookmarkL.png", "Toggle"},
    {"previous-bookmark", "Previous Bookmark", "<Primary>comma", "Main", "Bookmarks", "BookmarkPrevL.png", "Previous"},
    {"next-bookmark", "Next Bookmark", "<Primary>period", "Main", "Bookmarks", "BookmarkNextL.png", "Next"},
    {"clear-bookmarks", "Clear Bookmarks", "<Primary><Alt>m", "Main", "Bookmarks"},
    {"run", "Run", "<Primary><Alt>Return", "Main", "Launch", "PlayL.png"},
    {"launch-manager", "Open File Manager", "<Primary><Alt><Shift>v"},
    {"launch-terminal", "Open Terminal", "<Primary><Alt><Shift>y"},
    {"configure-launch", "Configure Custom Commands", "<Primary><Alt><Shift>x"},
    {"functions", "Functions", "<Primary><Alt>j", "Main", "Code", "func32.png"},
    {"corresponding", "Corresponding File", "F4|<Alt>o", "Main", "Code", "HeaderSourceL.png"},
    {"syntax-language", "Syntax Language", "<Primary><Alt>y", "Main", "Code", "CodeStyleL.png"},
    {"comment", "Comment", "<Primary><Alt>c", "Main", "Code", "CommentL.png"},
    {"uncomment", "Uncomment", "<Primary><Alt>u", "Main", "Code", "UnCommentL.png"},
    {"toggle-comment", "Toggle Comment", "<Primary>slash", "Main", "Code"},
    {"block-comment", "Toggle Block Comment", "<Primary><Alt><Shift>c", "Main", "Code"},
    {"automatic-completion", "Suggest While Typing", "<Primary><Alt><Shift>a", "Main", "Code", "autocomplete.png"},
    {"completion", "Complete Word", "<Primary>space", "Main", "Code"},
    {"configure-snippets", "Configure Code Snippets", "<Primary><Alt><Shift>s", "Main", "Code"},
    {"snippet", "Insert Snippet", "<Primary><Alt>s", "Main", "Code"},
    {"duplicate", "Duplicate", "<Primary>d", "Main", "Other operations", "LineDupL.png"},
    {"uppercase", "Uppercase", "<Primary><Shift>u", "Main", "Other operations", "UpperCaseS.png"},
    {"wrap", "Word Wrap", "<Alt><Shift>w", "Main", "Other operations", "LineWrapL.png"},
    {"whitespace", "Whitespace", "<Primary><Alt>h", "Main", "Other operations", "WhitespaceL.png"},
    {"eol", "Line Endings", "<Primary><Alt>e", "Main", "Other operations", "crlfS.png"},
    {"move-up", "Move Up", "<Alt>Up", "Main", "Other operations"},
    {"move-down", "Move Down", "<Alt>Down", "Main", "Other operations"},
    {"split-lines", "Split Lines", "<Primary><Alt><Shift>l", "Main", "Other operations"},
    {"join-lines", "Join Lines", "<Primary><Alt><Shift>j", "Main", "Other operations"},
    {"sort-lines", "Sort Lines", "<Primary><Alt><Shift>o", "Main", "Other operations"},
    {"multi-edit", "Edit All Occurrences", "<Primary><Shift>l|<Primary>F2", "Main", "Other operations"},
    {"remove-empty", "Remove Empty Lines", "<Primary><Alt><Shift>e", "Main", "Other operations"},
    {"lowercase", "Lowercase", "<Primary>u", "Main", "Other operations"},
    {"trim", "Trim Trailing Whitespace", "<Alt><Shift>j", "Main", "Other operations"},
    {"tabs-to-spaces", "Tabs to Spaces", "<Primary><Alt><Shift>t", "Main", "Other operations"},
    {"spaces-to-tabs", "Spaces to Tabs", "<Primary><Alt><Shift>b", "Main", "Other operations"},
    {"line-ends", "Edit at Line Ends", "<Alt><Shift>i", "Main", "Other operations"},
    {"select-all", "Select All", "<Primary>a", "Main", "Other operations"},
    {"wrap-indent", "Indent Wrapped Lines", "<Primary><Alt><Shift>w", "Main", "Other operations"},
    {"spell-check", "Spell Checker", "<Primary><Alt>k", "Main", "Spell Check", "SpellCheckL.png"},
    {"spell-language", "Spelling Language", "<Primary><Alt><Shift>k", "Main", "Spell Check"},
    {"spell-correct", "Check Spelling at Caret", "<Primary><Alt><Shift>h", "Main", "Spell Check"},
    {"spell-comments", "Only Comments, Strings and Text", "<Primary><Alt><Shift>m", "Main", "Spell Check"},
    {"spell-uppercase", "Include Uppercase", "<Primary><Alt><Shift>u", "Main", "Spell Check"},
    {"restore-session", "Load Last Session", "<Primary><Alt><Shift>r", "Other", "Workspace", "SessionLoadL.png"},
    {"restore-on-start", "Load Session on Start", "<Primary><Alt><Shift>i", "Other", "Workspace", "SessionAutoL.png"},
    {"save-session-drafts", "Auto-save on Close", "<Primary><Alt><Shift>d", "Other", "Workspace"},
    {"reveal-file", "Show in File Tree", "<Primary><Alt><Shift>f", "Other", "Workspace"},
    {"palette", "Commands", "<Primary><Shift>p", "Other", "Workspace"},
    {"font", "Editor Font", "<Primary><Alt>p", "Other", "Font", "StyleConfigL.png"},
    {"font-smoothing", "Font Smoothing", "<Primary><Alt><Shift>n", "Other", "Font"},
    {"print", "Print", "<Primary>p", "Other", "Print", "PrintL.png"},
    {"page-setup", "Page Setup", "<Primary><Alt><Shift>p", "Other", "Print", "PageSetupL.png"},
    {"print-now", "Print to Default Printer", "<Primary><Alt><Shift>q", "Other", "Print"},
    {"workspace", "File Tree", "<Primary><Shift>d", "Other", "View", "FileTreeL.png"},
    {"line-numbers", "Line Numbers", "<Alt><Shift>n", "Other", "View", "LineNumbersL.png"},
    {"right-margin", "Right Margin", "<Alt><Shift>m", "Other", "View", "VEdgeL.png"},
    {"indentation-guides", "Indentation Guides", "<Alt><Shift>g", "Other", "View"},
    {"fold-all", "Toggle All Folds", "<Alt><Shift>f", "Other", "View"},
    {"folding-on", "Show Folding Margin", "<Alt><Shift>o", "Other", "View"},
    {"folding-off", "Hide Folding Margin", "<Alt><Shift>h", "Other", "View"},
    {"fold-current", "Toggle Current Fold", "<Alt><Shift>c", "Other", "View"},
    {"fold-collapse", "Collapse All", "<Alt><Shift>l", "Other", "View"},
    {"fold-expand", "Expand All", "<Alt><Shift>e", "Other", "View"},
    {"reload-as", "Reload with Encoding", "<Alt><Shift>r", "Other", "Encoding", "RefreshL.png"},
    {"document-format", "Document Format", "<Alt><Shift>d", "Other", "Encoding", "CodeStyleL.png"},
    {"auto-braces", "Automatic Braces", "<Alt><Shift>b", "Other", "Misc", "AutoBraces.png"},
    {"theme", "Toggle Dark Mode", "<Primary><Alt>d", "Other", "Misc", "DarkThemeL.png"},
    {"configure-styles", "Configure Styles", "<Alt><Shift>s", "Other", "Misc", "StyleConfigL.png"},
    {"configure-shortcuts", "Keyboard Shortcuts", "<Alt><Shift>k", "Other", "Misc", "KeyShortCutsL.png"},
    {"system-theme", "Use System Theme", "<Alt><Shift>t", "Other", "Misc"},
    {"open-path", "Open Path at Cursor", "<Alt><Shift>p", "Other", "Navigation", "OpenL.png"},
    {"brace", "Matching Brace", "<Primary>b|<Primary>bracketright", "Other", "Navigation", "AutoBraces.png"},
    {"zoom-in", "Zoom In", "<Primary>plus|<Primary>equal|<Primary>KP_Add", "Other", "Zoom", "zoom-in"},
    {"zoom-out", "Zoom Out", "<Primary>minus|<Primary>KP_Subtract", "Other", "Zoom", "zoom-out"},
    {"zoom-reset", "Actual Size", "<Primary>0|<Primary>KP_0", "Other", "Zoom", "zoom-original"},
    {"configuration", "Preferences", "<Primary><Alt>comma"},
    {"toggle-ribbon", "Show or Hide Ribbon", "<Primary>F1"},
    {"save-all", "Save All", "<Primary><Shift>s"},
    {"auto-save", "Auto Save", "<Alt><Shift>a"},
    {"save-as", "Save As", "<Alt><Shift>F2"},
#ifdef __APPLE__
    {"quit", "Quit", ""},
#else
    {"quit", "Exit", "<Primary>q"},
#endif
    {"new-copy", "New Copy of Tab", ""},
    {"copy-formatted", "Copy with Syntax Highlighting", "<Primary><Shift>c"},
    {"cut-formatted", "Cut with Syntax Highlighting", "<Primary><Shift>x"},
    {"mark-1", "Mark Selection with Style 1", ""},
    {"mark-2", "Mark Selection with Style 2", ""},
    {"mark-3", "Mark Selection with Style 3", ""},
    {"mark-4", "Mark Selection with Style 4", ""},
    {"clear-marks", "Clear All Mark Styles", ""},
    {"select-braces", "Select to Matching Brace", "<Primary><Shift>b|<Primary><Shift>bracketright"},
    {"copy-path", "Copy Path", ""},
    {"copy-name", "Copy Name", ""},
    {"copy-dir", "Copy Directory", ""},
    {"delete-file", "Move File to Trash", ""},
    {"file-properties", "File Properties", ""},
    {"fold-level-0", "Toggle Fold Level 0", "<Primary><Shift>0"},
    {"fold-level-1", "Toggle Fold Level 1", "<Primary><Shift>1"},
    {"fold-level-2", "Toggle Fold Level 2", "<Primary><Shift>2"},
    {"fold-level-3", "Toggle Fold Level 3", "<Primary><Shift>3"},
    {"fold-level-4", "Toggle Fold Level 4", "<Primary><Shift>4"},
    {"fold-level-5", "Toggle Fold Level 5", "<Primary><Shift>5"},
    {"fold-level-6", "Toggle Fold Level 6", "<Primary><Shift>6"},
    {"fold-level-7", "Toggle Fold Level 7", "<Primary><Shift>7"},
    {"fold-level-8", "Toggle Fold Level 8", "<Primary><Shift>8"},
    {"fold-level-9", "Toggle Fold Level 9", "<Primary><Shift>9"},
    {"close-all", "Close All Tabs", ""},
    {"close-others", "Close Other Tabs", ""},
    {"close", "Close Tab", "<Primary>w|<Primary>F4"},
    {"next-tab", "Next Tab", "<Primary>Page_Down"},
    {"previous-tab", "Previous Tab", "<Primary>Page_Up"},
    {"find-selected-previous", "Previous Selected Text", "<Primary><Shift>F3"},
};

static_assert([] {
    for (const auto& command : commands)
        if (command.tab && !*command.keys) return false;
    return true;
}(), "Every ribbon command needs a default keyboard shortcut");

std::string shortcutLabel(const Command& command)
{
    if (!*command.keys)
        return {};
    std::string first(command.keys);
    first = first.substr(0, first.find('|'));
    guint key;
    GdkModifierType modifiers;
    gtk_accelerator_parse(first.c_str(), &key, &modifiers);
    gchar* label = gtk_accelerator_get_label(key, modifiers);
    std::string result(label);
    g_free(label);
    return result;
}
}

void registerShortcuts(GtkApplication* app)
{
    for (int index = 1; index <= 9; ++index)
    {
        auto number = std::to_string(index);
        auto action = "win.select-tab(" + number + ")";
        auto digit = "<Primary>" + number;
        auto keypad = "<Primary>KP_" + number;
        const gchar* keys[]{digit.c_str(), keypad.c_str(), nullptr};
        gtk_application_set_accels_for_action(app, action.c_str(), keys);
    }
    for (const auto& command : commands)
    {
        if (!*command.keys)
            continue;
        auto** keys = g_strsplit(command.keys, "|", -1);
        auto action = std::string("win.") + command.action;
        gtk_application_set_accels_for_action(app, action.c_str(), const_cast<const gchar**>(keys));
        g_strfreev(keys);
    }
}

namespace
{
void installRibbonStyle()
{
    revpad_ribbon_register_resource();
    auto* provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, R"(
        #workspace-split > separator.wide { min-width: 7px; background-color: alpha(currentColor, 0.12); }
        #workspace-split > separator.wide:hover { background-color: @theme_selected_bg_color; }
        .revpad-dark-recents separator {
            min-height: 2px;
            background-image: none;
            background-color: alpha(@theme_fg_color, 0.72);
            opacity: 1;
        }
        .revpad-tabs button { border-radius: 0; border: 0; padding: 1px 12px; min-height: 20px; }
        .revpad-tabs button:checked { box-shadow: inset 0 -2px @theme_selected_bg_color; }
        .revpad-command { padding: 0 2px; min-height: 16px; min-width: 16px; }
        .revpad-split-arrow { padding: 0; min-width: 12px; }
        .revpad-artwork { -gtk-icon-shadow: 0 1px 1px alpha(currentColor, 0.65),
                                           0 -1px 1px alpha(currentColor, 0.65); }
        .revpad-caption { padding: 0 3px; min-height: 18px; font-size: 90%; }
    )", -1, nullptr);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

std::string ribbonCaption(std::string text)
{
    // Break at the word boundary nearest the middle of the caption.
    auto split = text.npos;
    size_t distance = text.size();
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] != ' ' || text[i + 1] == '/') continue;
        size_t left = i, right = text.size() - i - 1;
        size_t difference = left > right ? left - right : right - left;
        if (difference < distance) { split = i; distance = difference; }
    }
    if (split != text.npos) text[split] = '\n';
    return text;
}

GtkWidget* ribbonButton(const Command& command, bool primary, GtkSizeGroup* primaryLabels)
{
    std::string_view name = command.action;
    bool toggle = name == "spell-check" || name == "auto-braces" || name == "show-git-changes" || name == "automatic-completion" || name == "restore-on-start" ||
                  name == "theme" || name == "system-theme" || name == "line-numbers" || name == "indentation-guides" ||
                  name == "wrap-indent" || name == "wrap" || name == "whitespace" || name == "eol";
    const char* label = command.shortTitle ? command.shortTitle : command.title;
    auto* button = name == "run" ? gtk_menu_button_new() : toggle ? gtk_toggle_button_new() : gtk_button_new();
    GtkWidget* image;
    if (g_str_has_suffix(command.icon, ".png"))
    {
        auto path = std::string("/org/revpad/ribbon/") + command.icon;
        int scale = gtk_widget_get_scale_factor(button);
        int pixels = (primary ? 32 : 16) * scale;
        auto* pixbuf = gdk_pixbuf_new_from_resource_at_scale(path.c_str(), pixels, pixels, TRUE, nullptr);
        auto* surface = gdk_cairo_surface_create_from_pixbuf(pixbuf, scale, nullptr);
        image = gtk_image_new_from_surface(surface);
        gtk_style_context_add_class(gtk_widget_get_style_context(image), "revpad-artwork");
        cairo_surface_destroy(surface);
        g_object_unref(pixbuf);
    }
    else
    {
        image = gtk_image_new_from_icon_name(command.icon, primary ? GTK_ICON_SIZE_LARGE_TOOLBAR : GTK_ICON_SIZE_MENU);
        gtk_image_set_pixel_size(GTK_IMAGE(image), primary ? 32 : 16);
    }
    auto* content = gtk_box_new(primary ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL, 1);
    gtk_widget_set_halign(content, primary ? GTK_ALIGN_CENTER : GTK_ALIGN_START);
    gtk_widget_set_valign(content, GTK_ALIGN_CENTER);
    gtk_widget_set_size_request(image, primary ? 32 : 16, primary ? 32 : 16);
    auto* caption = gtk_label_new(ribbonCaption(label).c_str());
    gtk_label_set_justify(GTK_LABEL(caption), primary ? GTK_JUSTIFY_CENTER : GTK_JUSTIFY_LEFT);
    gtk_label_set_yalign(GTK_LABEL(caption), 0);
    if (primary) gtk_size_group_add_widget(primaryLabels, caption);
    gtk_box_pack_start(GTK_BOX(content), image, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content), caption, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(button), content);
    atk_object_set_name(gtk_widget_get_accessible(button), command.title);
    gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
    gtk_style_context_add_class(gtk_widget_get_style_context(button), "revpad-command");
    auto key = shortcutLabel(command);
    auto tip = std::string(command.title);
    if (!key.empty())
        tip += " (" + key + ")";
    gtk_widget_set_tooltip_text(button, tip.c_str());
    if (name == "run")
    {
        auto* menu = g_menu_new();
        populateLaunchMenu(menu);
        gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(button), G_MENU_MODEL(menu));
        auto* popover = gtk_menu_button_get_popover(GTK_MENU_BUTTON(button));
        g_signal_connect_swapped(popover, "show", G_CALLBACK(populateLaunchMenu), menu);
        g_object_unref(menu);
        return button;
    }
    gtk_actionable_set_action_name(GTK_ACTIONABLE(button), (std::string("win.") + command.action).c_str());
    if (name == "save" || name == "find")
    {
        auto* split = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        auto* choices = gtk_menu_button_new();
        auto* menu = g_menu_new();
        const char* tooltip;
        if (name == "save")
        {
            g_menu_append(menu, "Save As", "win.save-as");
            g_menu_append(menu, "Save All", "win.save-all");
            g_menu_append(menu, "Auto Save", "win.auto-save");
            tooltip = "More save options";
        }
        else
        {
            g_menu_append(menu, "Capture Regex", "win.regex-capture");
            g_menu_append(menu, "Definition", "win.definition");
            g_menu_append(menu, "References", "win.references");
            g_menu_append(menu, "Peek Definition", "win.peek");
            tooltip = "More find options";
        }
        gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(choices), G_MENU_MODEL(menu));
        g_object_unref(menu);
        gtk_style_context_add_class(gtk_widget_get_style_context(choices), "revpad-split-arrow");
        gtk_button_set_relief(GTK_BUTTON(choices), GTK_RELIEF_NONE);
        gtk_widget_set_tooltip_text(choices, tooltip);
        atk_object_set_name(gtk_widget_get_accessible(choices), tooltip);
        gtk_box_pack_start(GTK_BOX(split), button, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(split), choices, FALSE, FALSE, 0);
        return split;
    }
    return button;
}

GtkWidget* ribbonGroup(const Command* first, const Command* end, GtkSizeGroup* primaryLabels, GtkSizeGroup* footers, bool compact)
{
    auto* group = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    auto* grid = gtk_grid_new();
    gtk_box_pack_start(GTK_BOX(group), grid, TRUE, TRUE, 0);
    constexpr int rows = 2;
    auto* menu = g_menu_new();
    std::string_view title = first->group;
    bool largeGroup = title == "File" || title == "Review" || title == "Git Changes";
    int index = 0;
    for (auto* command = first; command != end; ++command)
    {
        if (!command->icon || (compact && !largeGroup && index > rows))
        {
            auto action = std::string("win.") + command->action;
            g_menu_append(menu, command->title, action.c_str());
            continue;
        }
        bool primary = largeGroup || index == 0;
        gtk_grid_attach(GTK_GRID(grid), ribbonButton(*command, primary, primaryLabels),
                        primary ? index : 1 + (index - 1) / rows, primary ? 0 : (index - 1) % rows, 1, primary ? rows : 1);
        ++index;
    }
    GtkWidget* caption = gtk_label_new(ribbonCaption(first->group).c_str());
    gtk_label_set_justify(GTK_LABEL(caption), GTK_JUSTIFY_CENTER);
    if (g_menu_model_get_n_items(G_MENU_MODEL(menu)))
    {
        auto* button = gtk_menu_button_new();
        auto* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
        gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
        gtk_box_pack_start(GTK_BOX(box), caption, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), gtk_image_new_from_icon_name("pan-down-symbolic", GTK_ICON_SIZE_MENU), FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(button), box);
        gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(button), G_MENU_MODEL(menu));
        gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
        auto tip = std::string("More ") + first->group + " commands";
        gtk_widget_set_tooltip_text(button, tip.c_str());
        atk_object_set_name(gtk_widget_get_accessible(button), tip.c_str());
        caption = button;
    }
    g_object_unref(menu);
    gtk_style_context_add_class(gtk_widget_get_style_context(caption), "revpad-caption");
    gtk_size_group_add_widget(footers, caption);
    gtk_box_pack_end(GTK_BOX(group), caption, FALSE, FALSE, 0);
    return group;
}

void fitRibbonPage(GtkWidget*, GtkAllocation* allocation, GtkBox* page)
{
    auto width = [](GtkWidget* widget) {
        int natural = 0;
        gtk_widget_get_preferred_width(widget, nullptr, &natural);
        return natural;
    };
    auto* children = gtk_container_get_children(GTK_CONTAINER(page));
    int needed = 2 * gtk_container_get_border_width(GTK_CONTAINER(page));
    for (auto* item = children; item; item = item->next)
    {
        auto* group = GTK_WIDGET(item->data);
        if (GTK_IS_STACK(group)) group = gtk_stack_get_child_by_name(GTK_STACK(group), "full");
        needed += width(group);
        if (item->next) needed += gtk_box_get_spacing(page);
    }
    bool changed = false;
    for (auto* item = g_list_last(children); item; item = item->prev)
    {
        if (!GTK_IS_STACK(item->data)) continue;
        auto* stack = GTK_STACK(item->data);
        bool compact = needed > allocation->width;
        if (compact)
            needed -= width(gtk_stack_get_child_by_name(stack, "full")) - width(gtk_stack_get_child_by_name(stack, "compact"));
        const char* variant = compact ? "compact" : "full";
        if (g_strcmp0(gtk_stack_get_visible_child_name(stack), variant) == 0) continue;
        gtk_stack_set_visible_child_name(stack, variant);
        changed = true;
    }
    g_list_free(children);
    gtk_widget_set_margin_bottom(GTK_WIDGET(page), needed > allocation->width ? 14 : 0);
    // Reallocate the columns after GTK finishes allocating their scrolling viewport.
    if (changed)
        g_idle_add_full(G_PRIORITY_HIGH_IDLE, +[](gpointer data) -> gboolean {
            gtk_widget_queue_resize(GTK_WIDGET(data));
            return G_SOURCE_REMOVE;
        }, g_object_ref(page), g_object_unref);
}

}

GtkWidget* createRibbon(GtkWindow* frame)
{
    static const bool initialized = (installRibbonStyle(), true);
    (void)initialized;
    auto* layout = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    auto* stack = gtk_stack_new();
    gtk_stack_set_vhomogeneous(GTK_STACK(stack), FALSE);
    gtk_stack_set_hhomogeneous(GTK_STACK(stack), FALSE);
    auto* switcher = gtk_stack_switcher_new();
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(switcher), GTK_STACK(stack));
    gtk_style_context_add_class(gtk_widget_get_style_context(switcher), "revpad-tabs");
    gtk_widget_set_halign(switcher, GTK_ALIGN_START);
    auto* header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    auto* toggle = gtk_check_button_new_with_label("Ribbon");
    gtk_widget_set_name(toggle, "ribbon-toggle");
    auto* toggleAction = g_simple_action_new_stateful("toggle-ribbon", nullptr,
        g_variant_new_boolean(Preferences::get().flag("show-ribbon", true)));
    g_signal_connect_object(toggleAction, "activate", G_CALLBACK(gtk_button_clicked), toggle, G_CONNECT_SWAPPED);
    g_action_map_add_action(G_ACTION_MAP(frame), G_ACTION(toggleAction));
    g_object_unref(toggleAction);
    auto* app = gtk_window_get_application(frame);
    auto** accels = gtk_application_get_accels_for_action(app, "win.toggle-ribbon");
    if (accels[0])
    {
        guint key;
        GdkModifierType modifiers;
        gtk_accelerator_parse(accels[0], &key, &modifiers);
        auto* label = gtk_accelerator_get_label(key, modifiers);
        gtk_widget_set_tooltip_text(toggle, (std::string("Show or hide the ribbon (") + label + ")").c_str());
        g_free(label);
    }
    g_strfreev(accels);
    gtk_widget_set_margin_start(toggle, 4);
    gtk_box_pack_start(GTK_BOX(header), toggle, FALSE, FALSE, 0);
    for (const auto* action : {"palette", "configuration"})
    {
        const char* title = g_str_equal(action, "palette") ? "Command Palette" : "Preferences";
        auto* button = gtk_button_new_with_label(title);
        gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
        gtk_style_context_add_class(gtk_widget_get_style_context(button), "revpad-command");
        gtk_actionable_set_action_name(GTK_ACTIONABLE(button), (std::string("win.") + action).c_str());
        for (const auto& command : commands)
            if (g_str_equal(command.action, action))
                gtk_widget_set_tooltip_text(button, (std::string(title) + " (" + shortcutLabel(command) + ")").c_str());
        gtk_box_pack_start(GTK_BOX(header), button, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(header), switcher, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(layout), header, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(layout), stack, FALSE, FALSE, 0);

    auto* primaryLabels = gtk_size_group_new(GTK_SIZE_GROUP_VERTICAL);
    auto* footers = gtk_size_group_new(GTK_SIZE_GROUP_VERTICAL);
    GtkWidget* page = nullptr;
    std::string_view currentTab;
    for (auto* command = std::begin(commands); command != std::end(commands);)
    {
        if (!command->tab)
        {
            ++command;
            continue;
        }
        if (currentTab != command->tab)
        {
            currentTab = command->tab;
            page = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 1);
            gtk_container_set_border_width(GTK_CONTAINER(page), 1);
            auto* scroll = gtk_scrolled_window_new(nullptr, nullptr);
            gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
            g_signal_connect(scroll, "size-allocate", G_CALLBACK(fitRibbonPage), page);
            gtk_container_add(GTK_CONTAINER(scroll), page);
            gtk_stack_add_titled(GTK_STACK(stack), scroll, command->tab, command->tab);
        }
        else
            gtk_box_pack_start(GTK_BOX(page), gtk_separator_new(GTK_ORIENTATION_VERTICAL), FALSE, FALSE, 0);
        auto* first = command++;
        while (command != std::end(commands) && g_strcmp0(command->tab, first->tab) == 0 &&
               g_strcmp0(command->group, first->group) == 0)
            ++command;
        auto* group = ribbonGroup(first, command, primaryLabels, footers, false);
        int buttons = 0;
        for (auto* entry = first; entry != command; ++entry)
            if (entry->icon) ++buttons;
        if (buttons > 3)
        {
            auto* variants = gtk_stack_new();
            gtk_stack_set_homogeneous(GTK_STACK(variants), FALSE);
            gtk_stack_add_named(GTK_STACK(variants), group, "full");
            gtk_stack_add_named(GTK_STACK(variants), ribbonGroup(first, command, primaryLabels, footers, true), "compact");
            group = variants;
        }
        gtk_box_pack_start(GTK_BOX(page), group, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(layout), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
    g_object_unref(primaryLabels);
    g_object_unref(footers);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(toggle), Preferences::get().flag("show-ribbon", true));
    for (auto* part : {switcher, stack})
    {
        gtk_widget_show_all(part);
        gtk_widget_set_no_show_all(part, TRUE);
        g_object_bind_property(toggle, "active", part, "visible", G_BINDING_SYNC_CREATE);
    }
    g_signal_connect_object(toggle, "toggled", G_CALLBACK(+[](GtkToggleButton* button, gpointer action) {
        bool visible = gtk_toggle_button_get_active(button);
        Preferences::get().setFlag("show-ribbon", visible);
        g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_boolean(visible));
    }), toggleAction, G_CONNECT_DEFAULT);
    return layout;
}

void chooseCommand(GtkWindow* parent)
{
    std::vector<ChoiceRow> rows;
    std::vector<const Command*> available;
    for (const auto& command : commands)
    {
        if (g_str_equal(command.action, "palette") || !g_action_group_get_action_enabled(G_ACTION_GROUP(parent), command.action))
            continue;
        rows.push_back({command.title, shortcutLabel(command)});
        available.push_back(&command);
    }
    auto launchers = Preferences::get().launchCommands();
    std::vector<std::string> custom;
    for (size_t i = 0; i < launchers.size(); ++i)
    {
        if (launchers[i].command.empty())
            continue;
        auto slot = std::to_string(i);
        rows.push_back({launchers[i].label.empty() ? "Custom Command " + slot : launchers[i].label, ""});
        custom.push_back("launch-" + slot);
    }
    int selected = chooseRow(parent, "Command Palette", "Find a command", "_Run", rows);
    if (selected >= static_cast<int>(available.size()))
        g_action_group_activate_action(G_ACTION_GROUP(parent), custom[selected - available.size()].c_str(), nullptr);
    else if (selected >= 0)
        g_action_group_activate_action(G_ACTION_GROUP(parent), available[selected]->action, nullptr);
}

void showConfiguration(GtkWindow* parent)
{
    std::vector<ChoiceRow> options;
    auto* actions = G_ACTION_GROUP(parent);
    for (const auto& command : commands)
    {
        // Follow File and Read-only belong to the current document.
        if (g_str_equal(command.action, "follow-file") || g_str_equal(command.action, "read-only")) continue;
        auto* type = g_action_group_get_action_state_type(actions, command.action);
        if (!type || !g_variant_type_equal(type, G_VARIANT_TYPE_BOOLEAN)) continue;
        const char* title = command.title;
        if (g_str_equal(command.action, "toggle-ribbon")) title = "Show Ribbon";
        if (g_str_equal(command.action, "theme")) title = "Dark Mode";
        options.push_back({title, std::string("win.") + command.action});
    }
    std::sort(options.begin(), options.end(), [](const auto& a, const auto& b) { return a.title < b.title; });
    showSwitchList(parent, options);
}
