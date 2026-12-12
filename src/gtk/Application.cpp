#include "Application.h"
#include "LauncherWait.h"
#include "../AutoBraces.h"
#include "RevealPosition.h"
#include "Appearance.h"
#include "SpellCheck.h"
#include "SnippetConfig.h"
#include "StyleConfig.h"
#include "Theme.h"
#include "icons/Icon.inc"
#include <algorithm>
#include <cmath>
#include <gtk/gtk.h>
#include "Scintilla.h"
#include "ScintillaWidget.h"
#include "../EditorHistory.h"
#include "../WrapSettings.h"
#include "Language.h"
#include "Launch.h"
#include "GitChanges.h"
#include "Workspace.h"
#include "FolderSearch.h"
#include "TextFormat.h"
#include "FindBar.h"
#include "RegexCapture.h"
#include "Functions.h"
#include "Drafts.h"
#include "SessionUndo.h"
#include "ClangLookup.h"
#include "CodeReview.h"
#include "DependencyView.h"
#include "EditCommands.h"
#include "EditorMenu.h"
#include "TextMarks.h"
#include "SortLines.h"
#include "Ribbon.h"
#include "UserShortcuts.h"
#include "TabSwitcher.h"
#include "ChoiceList.h"
#include "Preferences.h"
#include "FileWatch.h"
#include "FileCommands.h"
#include "Completion.h"
#include "ClipboardHistory.h"
#include "FormattedClipboard.h"
#include "Print.h"
#include "Peek.h"
#include "NavigationTrail.h"

namespace
{
using EditorHistory::Command;

struct EditorTab
{
    GtkWidget* frame;
    GtkWidget* widget;
    Scintilla::ScintillaCall editor;
    GFile* file;
    gchar* etag;
    Encoding encoding = Encoding::Utf8;
    TextMarks marks;
    std::unique_ptr<FindBar> findBar;
    std::unique_ptr<FileWatch> watch;
    std::unique_ptr<Completion> completion;
    GtkWidget* positionLabel{};
    GtkWidget* zoomButton{};
    GtkWidget* modeButton{};
    GtkWidget* formatButton{};
    GtkWidget* languageButton{};
    GtkWidget* page{};
    GtkWidget* tabLabel{};
    std::unique_ptr<GitChanges> git;
    std::string draftPath, recoveredName, draftError;
    guint draftTimer = 0;
    bool keepDraft = false, saving = false, closing = false;
    std::string autoSaveError;
    bool following = false, protectedBeforeFollow = false;
    CommentStyle comment;
    std::string_view language;
    std::optional<std::string_view> languageOverride;
    std::string digest;
    bool encodingExplicit = false;
    bool indentExplicit = false;
    bool eolExplicit = false;
    std::optional<Encoding> reloadEncoding;
    Encoding savedEncoding = Encoding::Utf8;
    bool spellingDirty = true;
    bool unsavedCopy = false;
    bool needsSaveAs = false;
    std::vector<std::shared_ptr<GApplicationCommandLine>> waiters;
    bool modified() { return unsavedCopy || editor.Modify() || encoding != savedEncoding; }

    ~EditorTab()
    {
        if (draftTimer)
            g_source_remove(draftTimer);
        g_clear_object(&file);
        g_free(etag);
    }
};

GtkNotebook* notebook(GtkWidget* frame)
{
    return GTK_NOTEBOOK(g_object_get_data(G_OBJECT(frame), "documents"));
}

EditorTab* tabAt(GtkNotebook* book, int index)
{
    if (index < 0)
        return nullptr;
    auto* page = gtk_notebook_get_nth_page(book, index);
    return page ? static_cast<EditorTab*>(g_object_get_data(G_OBJECT(page), "document")) : nullptr;
}

EditorTab* currentTab(gpointer frame)
{
    auto* book = notebook(GTK_WIDGET(frame));
    return tabAt(book, gtk_notebook_get_current_page(book));
}

JumpLocation location(EditorTab& tab)
{
    char* uri = tab.file ? g_file_get_uri(tab.file) : nullptr;
    JumpLocation result{uri ? uri : "", tab.editor.CurrentPos()};
    g_free(uri);
    return result;
}

NavigationTrail& trail(GtkWidget* frame)
{
    return *static_cast<NavigationTrail*>(g_object_get_data(G_OBJECT(frame), "navigation"));
}

void findAction(GSimpleAction* action, GVariant*, gpointer data)
{
    auto& tab = *currentTab(data);
    auto* name = g_action_get_name(G_ACTION(action));
    if (g_str_equal(name, "regex-capture")) showRegexCapture(tab.widget, tab.editor);
    else tab.findBar->command(name);
}

void fileAction(GSimpleAction* action, GVariant*, gpointer data)
{
    auto* tab = currentTab(data);
    if (tab)
        fileCommand(GTK_WINDOW(data), tab->file, g_action_get_name(G_ACTION(action)));
}

void syncViewActions(EditorTab& tab)
{
    auto set = [&](const char* name, bool enabled) {
        auto* action = g_action_map_lookup_action(G_ACTION_MAP(tab.frame), name);
        g_simple_action_set_state(G_SIMPLE_ACTION(action), g_variant_new_boolean(enabled));
    };
    bool showChanges = Preferences::get().flag("show-git-changes", true);
    set("show-git-changes", showChanges);
    for (auto key : {"previous-change", "next-change"})
        g_simple_action_set_enabled(G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(tab.frame), key)), showChanges && tab.file);
    bool marked = hasBookmarks(tab.editor);
    for (auto key : {"previous-bookmark", "next-bookmark", "clear-bookmarks"})
        g_simple_action_set_enabled(G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(tab.frame), key)), marked);
    bool locked = tab.editor.ReadOnly();
    set("read-only", locked);
    set("follow-file", tab.following);
    auto* protect = g_action_map_lookup_action(G_ACTION_MAP(tab.frame), "read-only");
    g_simple_action_set_enabled(G_SIMPLE_ACTION(protect), !tab.following);
    for (auto key : {"delete-selection", "cut", "cut-formatted", "paste", "paste-history", "duplicate", "move-up", "move-down", "remove-empty", "uppercase",
                     "lowercase", "join-lines", "split-lines", "sort-lines", "trim", "tabs-to-spaces", "spaces-to-tabs", "document-format", "snippet", "completion", "replace-one", "replace-all"})
    {
        auto* action = g_action_map_lookup_action(G_ACTION_MAP(tab.frame), key);
        g_simple_action_set_enabled(G_SIMPLE_ACTION(action), !locked);
    }
    for (auto key : {"comment", "uncomment", "toggle-comment"})
        g_simple_action_set_enabled(G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(tab.frame), key)),
                                   !locked && (!tab.comment.line.empty() || (!tab.comment.begin.empty() && !tab.comment.end.empty())));
    auto* blockComment = g_action_map_lookup_action(G_ACTION_MAP(tab.frame), "block-comment");
    g_simple_action_set_enabled(G_SIMPLE_ACTION(blockComment), !locked && !tab.comment.begin.empty() && !tab.comment.end.empty());
    set("theme", editorUsesDarkTheme());
    set("auto-save", Preferences::get().flag("auto-save", false));
    set("font-smoothing", Preferences::get().flag("font-smoothing", false));
    set("auto-braces", Preferences::get().flag("auto-braces", true));
    set("spell-check", Preferences::get().flag("spell-check", false));
    set("spell-comments", Preferences::get().flag("spell-comments", false));
    set("spell-uppercase", Preferences::get().flag("spell-uppercase", true));
    set("automatic-completion", Preferences::get().flag("automatic-completion", true));
    set("system-theme", Preferences::get().flag("system-theme", false));
    set("indentation-guides", tab.editor.IndentationGuides() != Scintilla::IndentView::None);
    set("line-numbers", Preferences::get().flag("line-numbers", true));
    set("wrap-indent", tab.editor.WrapIndentMode() == Scintilla::WrapIndentMode::Indent);
    set("wrap", tab.editor.WrapMode() != Scintilla::Wrap::None);
    set("whitespace", tab.editor.ViewWS() != Scintilla::WhiteSpace::Invisible);
    set("eol", tab.editor.ViewEOL());
}

void syncHistory(EditorTab& window)
{
    auto* actions = G_ACTION_MAP(window.frame);
    for (auto command : {Command::Undo, Command::Redo})
    {
        const char* name = command == Command::Undo ? "undo" : "redo";
        auto* action = g_action_map_lookup_action(actions, name);
        g_simple_action_set_enabled(G_SIMPLE_ACTION(action), !window.editor.ReadOnly() && EditorHistory::Available(window.editor, command));
    }
}

void history(GSimpleAction* action, GVariant*, gpointer data)
{
    auto& window = *currentTab(data);
    auto command = g_str_equal(g_action_get_name(G_ACTION(action)), "undo") ? Command::Undo : Command::Redo;
    EditorHistory::Execute(window.editor, command);
    gtk_widget_grab_focus(window.widget);
    syncHistory(window);
}

void updateLineNumbers(Scintilla::ScintillaCall& editor)
{
    if (!Preferences::get().flag("line-numbers", true))
    {
        editor.SetMarginWidthN(0, 0);
        return;
    }
    auto digits = std::to_string(editor.LineCount()).size();
    std::string sample(std::max<size_t>(3, digits), '9');
    editor.SetMarginWidthN(0, editor.TextWidth(STYLE_LINENUMBER, sample.c_str()) + 8);
}

void loadSyntaxOverride(EditorTab& tab)
{
    if (!tab.file) return;
    auto saved = Preferences::get().syntaxLanguage(tab.file);
    if (!saved) return;
    if (saved->empty())
        tab.languageOverride = std::string_view{};
    else
        for (auto language : availableLanguages())
            if (language == *saved)
            {
                tab.languageOverride = language;
                break;
            }
}

void setFileLanguage(EditorTab& window)
{
    applyEditorTheme(window.widget, window.editor);
    gchar* basename = window.file ? g_file_get_basename(window.file) : nullptr;
    gchar* path = window.file ? g_file_get_path(window.file) : nullptr;
    window.language = window.languageOverride ? *window.languageOverride :
        detectDocumentLanguage(basename ? basename : "", path ? path : "", window.editor);
    g_free(path);
    window.comment = configureLanguage(window.editor, window.language, editorUsesDarkTheme());
    window.completion->setLanguage(window.language);
    g_free(basename);
}

void updateSaveAll(GtkWidget* frame)
{
    if (gtk_widget_in_destruction(frame))
        return;
    auto* book = notebook(frame);
    bool dirty = false;
    for (int i = 0; i < gtk_notebook_get_n_pages(book) && !dirty; ++i)
        dirty = tabAt(book, i)->modified();
    auto* action = g_action_map_lookup_action(G_ACTION_MAP(frame), "save-all");
    g_simple_action_set_enabled(G_SIMPLE_ACTION(action), dirty);
}

void updateTitle(EditorTab& window)
{
    updateSaveAll(window.frame);
    const char* prefix = window.modified() ? "* " : "";
    gchar* basename = window.file ? g_file_get_basename(window.file) : g_strdup(window.recoveredName.empty() ? "Untitled" : window.recoveredName.c_str());
    gtk_label_set_text(GTK_LABEL(window.tabLabel), (std::string(prefix) + basename).c_str());
    g_free(basename);
    gchar* name = window.file ? g_file_get_parse_name(window.file) : g_strdup(window.recoveredName.empty() ? "Untitled" : window.recoveredName.c_str());
    gtk_widget_set_tooltip_text(window.tabLabel, name);
    if (currentTab(window.frame) == &window)
    {
        for (auto key : {"copy-name", "copy-dir", "copy-path", "file-properties", "delete-file", "reload-as", "reveal-file"})
        {
            auto* action = g_action_map_lookup_action(G_ACTION_MAP(window.frame), key);
            g_simple_action_set_enabled(G_SIMPLE_ACTION(action), window.file != nullptr);
        }
        auto* follow = g_action_map_lookup_action(G_ACTION_MAP(window.frame), "follow-file");
        g_simple_action_set_enabled(G_SIMPLE_ACTION(follow), window.file && g_file_is_native(window.file) && !window.modified());
        gtk_window_set_title(GTK_WINDOW(window.frame), (std::string(prefix) + name + " — RevPad").c_str());
    }
    g_free(name);
}

void updateZoom(EditorTab& tab)
{
    int base = std::max(100, tab.editor.StyleGetSizeFractional(STYLE_DEFAULT));
    int actual = std::max(100, base + tab.editor.Zoom() * 100);
    auto label = std::to_string((actual * 100 + base / 2) / base) + "%";
    gtk_button_set_label(GTK_BUTTON(tab.zoomButton), label.c_str());
}

void selectZoom(GSimpleAction*, GVariant* parameter, gpointer data)
{
    auto* tab = currentTab(data);
    int percent = g_variant_get_int32(parameter);
    if (percent < 25 || percent > 200)
        return;
    int base = tab->editor.StyleGetSizeFractional(STYLE_DEFAULT);
    tab->editor.SetZoom(static_cast<int>(std::lround(base * (percent - 100) / 10000.0)));
}

void updatePosition(EditorTab& window)
{
    auto pos = window.editor.CurrentPos();
    auto line = window.editor.LineFromPosition(pos) + 1;
    auto column = window.editor.Column(pos) + 1;
    auto text = "Ln " + std::to_string(line) + " / " + std::to_string(window.editor.LineCount()) +
                "   Col " + std::to_string(column);
    if (window.editor.Selections() > 1)
        text += "     " + std::to_string(window.editor.Selections()) + " selections";
    else if (!window.editor.SelectionEmpty())
    {
        auto start = window.editor.SelectionStart(), end = window.editor.SelectionEnd();
        auto lines = window.editor.LineFromPosition(end - 1) - window.editor.LineFromPosition(start) + 1;
        text += "     Selected " + std::to_string(end - start) + " bytes on " + std::to_string(lines) +
                (lines == 1 ? " line" : " lines");
    }
    gtk_button_set_label(GTK_BUTTON(window.modeButton), window.editor.Overtype() ? "OVR" : "INS");
    auto eol = window.editor.EOLMode();
    auto format = std::string(eol == Scintilla::EndOfLine::CrLf ? "CRLF" : eol == Scintilla::EndOfLine::Cr ? "CR" : "LF") +
        " · " + encodingName(window.encoding);
    gtk_button_set_label(GTK_BUTTON(window.formatButton), format.c_str());
    gtk_button_set_label(GTK_BUTTON(window.languageButton), window.language.empty() ? "Plain Text" : std::string(window.language).c_str());
    if (window.following)
        text += "     Following file";
    else if (window.editor.ReadOnly())
        text += "     Read-only";
    if (!window.modified()) window.autoSaveError.clear();
    if (!window.autoSaveError.empty())
        text += "     Auto Save: " + window.autoSaveError;
    if (!window.draftError.empty())
        text += "     Draft recovery: " + window.draftError;
    gtk_label_set_text(GTK_LABEL(window.positionLabel), text.c_str());
    auto size = "Buffer size: " + std::to_string(window.editor.Length()) + " bytes";
    size += "   Caret byte offset: " + std::to_string(pos);
    gtk_widget_set_tooltip_text(window.positionLabel, size.c_str());
}

// Saved ETags begin with the nonempty disk ETag, followed by a newline and digest.
constexpr char pendingDocumentTag[] = "\nnew-document";

bool snapshot(EditorTab& tab)
{
    GError* error = nullptr;
    if (!tab.modified())
    {
        if (removeDraft(tab.draftPath, &error))
            tab.draftPath.clear();
    }
    else
    {
        gchar* uri = tab.file ? g_file_get_uri(tab.file) : nullptr;
        std::string revision;
        if (tab.needsSaveAs) revision = pendingDocumentTag;
        else if (tab.etag) revision = std::string(tab.etag) + "\n" + tab.digest;
        Draft draft{tab.draftPath, uri ? uri : "", revision, tab.recoveredName,
            std::string(static_cast<const char*>(tab.editor.CharacterPointer()), tab.editor.Length()),
            tab.encoding, tab.editor.CurrentPos()};
        g_free(uri);
        if (writeDraft(draft, &error))
            tab.draftPath = std::move(draft.path);
    }
    tab.draftError = error ? error->message : "";
    g_clear_error(&error);
    updatePosition(tab);
    return tab.draftError.empty();
}

void scheduleDraft(EditorTab& tab)
{
    if (!tab.draftTimer)
        tab.draftTimer = g_timeout_add_seconds(5, [](gpointer data) -> gboolean {
            auto& tab = *static_cast<EditorTab*>(data);
            tab.draftTimer = 0;
            snapshot(tab);
            return G_SOURCE_REMOVE;
        }, &tab);
}

void showWindow(GtkApplication* app, GFile* file);

void openUris(GtkWidget* frame, gchar** uris)
{
    for (int i = 0; uris && uris[i]; ++i)
    {
        auto* file = g_file_new_for_uri(uris[i]);
        showWindow(gtk_window_get_application(GTK_WINDOW(frame)), file);
        g_object_unref(file);
    }
}

MarkPatterns& markPatterns(GtkWidget* frame)
{
    return *static_cast<MarkPatterns*>(g_object_get_data(G_OBJECT(frame), "mark-patterns"));
}

void markSelection(GSimpleAction* action, GVariant*, gpointer data)
{
    auto* tab = currentTab(data);
    auto& patterns = markPatterns(tab->frame);
    std::string_view command = g_action_get_name(G_ACTION(action));
    if (command == "clear-marks")
        patterns = {};
    else
        patterns[command.back() - '1'] = tab->editor.StringOfRange({tab->editor.SelectionStart(), tab->editor.SelectionEnd()});
    tab->marks.paint(tab->editor, patterns);
}

void autoSave(EditorTab& tab);

void notify(ScintillaObject*, gint, SCNotification* event, gpointer data)
{
    auto& window = *static_cast<EditorTab*>(data);
    if (event->nmhdr.code == SCN_MODIFIED && (event->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)))
    {
        window.spellingDirty = true;
        window.marks.invalidate();
        scheduleDraft(window);
        window.completion->modified(event->position, event->length, (event->modificationType & SC_MOD_INSERTTEXT) != 0);
    }
    if (event->nmhdr.code == SCN_FOCUSOUT)
        autoSave(window);
    if (event->nmhdr.code == SCN_PAINTED)
        window.marks.paint(window.editor, markPatterns(window.frame));
    if (event->nmhdr.code == SCN_URIDROPPED && event->text)
    {
        auto** uris = g_uri_list_extract_uris(event->text);
        openUris(window.frame, uris);
        g_strfreev(uris);
    }
    if (event->nmhdr.code == SCN_MARGINCLICK && event->margin == 2)
        clickFoldingMargin(window.editor, window.editor.LineFromPosition(event->position), event->modifiers);
    if (event->nmhdr.code == SCN_MARGINCLICK && event->margin == bookmarkMargin && !event->modifiers)
    {
        toggleBookmark(window.editor, window.editor.LineFromPosition(event->position));
        if (window.file)
            Preferences::get().setBookmarks(window.file, bookmarkLines(window.editor));
        syncViewActions(window);
    }
    if (window.git)
    {
        if (event->nmhdr.code == SCN_MODIFIED && (event->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT)))
        {
            window.git->dismissDeletion();
            window.git->refresh(false);
        }
        if (event->nmhdr.code == SCN_FOCUSOUT || event->nmhdr.code == SCN_ZOOM)
            window.git->dismissDeletion();
        if (event->nmhdr.code == SCN_UPDATEUI && (event->updated & (SC_UPDATE_V_SCROLL | SC_UPDATE_H_SCROLL | SC_UPDATE_SELECTION)))
            window.git->dismissMovedDeletion();
        if (event->nmhdr.code == SCN_FOCUSIN)
            window.git->refresh(true);
        if (event->nmhdr.code == SCN_MARGINCLICK && event->margin == 1)
            window.git->showDeletion(window.editor.LineFromPosition(event->position));
    }
    if (event->nmhdr.code == SCN_AUTOCSELECTION && event->text)
        window.completion->accept(event->text, event->position);
    if (event->nmhdr.code == SCN_CHARADDED)
    {
        indentNewLine(window.editor, event->ch);
        if (event->ch >= ' ' && window.completion->suggestPath()) return;
        if (event->ch == '=')
            window.completion->suggestCalculation();
        else if (event->ch == '/')
            window.completion->suggestClosingTag();
        else if (event->ch >= 128 || (event->ch > 0 && g_ascii_isalnum(event->ch)))
            window.completion->suggest(false);
    }
    if (event->nmhdr.code == SCN_ZOOM)
    {
        updateZoom(window);
        Preferences::get().setNumber("zoom", window.editor.Zoom());
    }
    if (event->nmhdr.code == SCN_ZOOM || (event->nmhdr.code == SCN_MODIFIED && event->linesAdded))
        updateLineNumbers(window.editor);
    if (event->nmhdr.code == SCN_UPDATEUI)
    {
        if (currentTab(window.frame) == &window)
            syncHistory(window);
        updatePosition(window);
        if ((window.spellingDirty || (event->updated & SC_UPDATE_V_SCROLL)) && Preferences::get().flag("spell-check", false))
        {
            window.spellingDirty = false;
            checkVisibleSpelling(window.editor, true, Preferences::get().flag("spell-uppercase", true), Preferences::get().flag("spell-comments", false));
        }
        if (event->updated & SC_UPDATE_SELECTION)
            highlightBrace(window.editor);
    }
    if (event->nmhdr.code == SCN_SAVEPOINTLEFT || event->nmhdr.code == SCN_SAVEPOINTREACHED)
        updateTitle(window);
}


GtkWidget* workspacePane(GtkWidget* frame)
{
    return GTK_WIDGET(g_object_get_data(G_OBJECT(frame), "workspace-pane"));
}

void workspaceAction(GSimpleAction* action, GVariant*, gpointer data)
{
    auto* frame = GTK_WIDGET(data);
    auto* pane = workspacePane(frame);
    if (g_str_equal(g_action_get_name(G_ACTION(action)), "reveal-file"))
    {
        if (auto* tab = currentTab(frame); tab && tab->file)
            revealWorkspaceFile(pane, tab->file);
        return;
    }
    if (g_str_equal(g_action_get_name(G_ACTION(action)), "workspace"))
    {
        if (!workspaceFolder(pane))
        {
            auto* tab = currentTab(frame);
            auto* folder = tab && tab->file ? g_file_get_parent(tab->file) : nullptr;
            if (!folder)
                folder = g_file_new_for_path(".");
            setWorkspaceFolder(pane, folder);
            g_object_unref(folder);
        }
        else
            gtk_widget_set_visible(pane, !gtk_widget_get_visible(pane));
        return;
    }
    auto* dialog = gtk_file_chooser_dialog_new("Open Folder", GTK_WINDOW(frame), GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
        "_Cancel", GTK_RESPONSE_CANCEL, "_Open", GTK_RESPONSE_ACCEPT, nullptr);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT)
    {
        auto* folder = gtk_file_chooser_get_file(GTK_FILE_CHOOSER(dialog));
        setWorkspaceFolder(pane, folder);
        g_object_unref(folder);
    }
    gtk_widget_destroy(dialog);
}

std::string pathAtCaret(Scintilla::ScintillaCall& editor)
{
    if (!editor.SelectionEmpty())
        return editor.StringOfRange({editor.SelectionStart(), editor.SelectionEnd()});
    const auto pos = editor.CurrentPos();
    const auto line = editor.LineFromPosition(pos);
    const auto start = editor.PositionFromLine(line);
    const auto text = editor.StringOfRange({start, editor.LineEndPosition(line)});
    const auto offset = static_cast<size_t>(pos - start);
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] != '"' && text[i] != '\'' && text[i] != '<')
            continue;
        const auto end = text.find(text[i] == '<' ? '>' : text[i], i + 1);
        if (end == text.npos)
            continue;
        if (i <= offset && offset <= end)
            return text.substr(i + 1, end - i - 1);
        i = end;
    }
    const auto part = [](unsigned char ch) {
        return g_ascii_isalnum(ch) || ch >= 128 || ch == '/' || ch == '.' || ch == '_' || ch == '-' || ch == '+';
    };
    auto first = offset, last = offset;
    while (first && part(text[first - 1])) --first;
    while (last < text.size() && part(text[last])) ++last;
    return text.substr(first, last - first);
}

void openPathAtCaret(GSimpleAction*, GVariant*, gpointer data)
{
    auto* frame = GTK_WIDGET(data);
    auto* tab = currentTab(frame);
    const auto path = pathAtCaret(tab->editor);
    if (path.empty() || path.find_first_of("\r\n") != path.npos || path.find('\0') != path.npos)
        return;
    auto* pane = workspacePane(frame);
    auto* parent = tab->file ? g_file_get_parent(tab->file) : nullptr;
    auto* workspace = workspaceFolder(pane);
    auto* file = parent ? g_file_resolve_relative_path(parent, path.c_str()) :
        workspace ? g_file_resolve_relative_path(workspace, path.c_str()) : g_file_new_for_path(path.c_str());
    g_clear_object(&parent);
    auto type = g_file_query_file_type(file, G_FILE_QUERY_INFO_NONE, nullptr);
    if (type == G_FILE_TYPE_UNKNOWN && workspace && !g_path_is_absolute(path.c_str()))
    {
        g_object_unref(file);
        file = g_file_resolve_relative_path(workspace, path.c_str());
        type = g_file_query_file_type(file, G_FILE_QUERY_INFO_NONE, nullptr);
    }
    if (type == G_FILE_TYPE_DIRECTORY)
        setWorkspaceFolder(pane, file);
    else if (type == G_FILE_TYPE_REGULAR)
        showWindow(gtk_window_get_application(GTK_WINDOW(frame)), file);
    else
    {
        auto* dialog = gtk_message_dialog_new(GTK_WINDOW(frame), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO,
            GTK_BUTTONS_CLOSE, "Could not open “%s”", path.c_str());
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
    }
    g_object_unref(file);
}

void searchFolder(GSimpleAction* action, GVariant*, gpointer data)
{
    auto* frame = GTK_WIDGET(data);
    auto* root = workspaceFolder(workspacePane(frame));
    auto* tab = currentTab(frame);
    GFile* folder = root ? G_FILE(g_object_ref(root)) : (tab->file ? g_file_get_parent(tab->file) : nullptr);
    if (!folder)
        folder = g_file_new_for_path(".");
    auto selection = tab->editor.StringOfRange({tab->editor.SelectionStart(), tab->editor.SelectionEnd()});
    if (selection.find_first_of("\r\n") != selection.npos) selection.clear();
    bool namesOnly = g_str_equal(g_action_get_name(G_ACTION(action)), "find-file");
    findInFolder(GTK_WINDOW(frame), folder, namesOnly, selection, [](GtkApplication* app, GFile* file, int line, int column, int length) {
        showWindow(app, file);
        auto* tab = currentTab(gtk_application_get_active_window(app));
        if (tab && tab->file && g_file_equal(file, tab->file))
        {
            auto row = std::min<Scintilla::Line>(line, tab->editor.LineCount()) - 1;
            auto start = tab->editor.PositionFromLine(row);
            auto end = tab->editor.LineEndPosition(row);
            auto match = std::min(start + column, end);
            revealSelection(tab->editor, match, std::min(match + length, end));
        }
    });
    g_object_unref(folder);
}

void historyJump(GSimpleAction* action, GVariant*, gpointer data)
{
    auto* frame = GTK_WIDGET(data);
    auto& history = trail(frame);
    auto target = history.step(g_str_equal(g_action_get_name(G_ACTION(action)), "back"), location(*currentTab(frame)));
    if (!target)
        return;
    history.travelling = true;
    auto* file = g_file_new_for_uri(target->uri.c_str());
    showWindow(gtk_window_get_application(GTK_WINDOW(frame)), file);
    auto* tab = currentTab(frame);
    if (tab && tab->file && g_file_equal(file, tab->file))
    {
        revealPosition(tab->editor, target->position);
        gtk_widget_grab_focus(tab->widget);
    }
    g_object_unref(file);
    history.travelling = false;
}

void lookupSymbol(GSimpleAction* action, GVariant*, gpointer data)
{
    auto* frame = GTK_WIDGET(data);
    auto& tab = *currentTab(frame);
    if (!tab.file || !g_file_is_native(tab.file))
    {
        auto* dialog = gtk_message_dialog_new(GTK_WINDOW(frame), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO,
            GTK_BUTTONS_CLOSE, "Save this source file locally before looking up a symbol.");
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        return;
    }
    auto* root = workspaceFolder(workspacePane(frame));
    auto* folder = root ? G_FILE(g_object_ref(root)) : g_file_get_parent(tab.file);
    auto* path = folder ? g_file_get_path(folder) : nullptr;
    g_clear_object(&folder);
    if (!path)
        return;

    std::vector<SourceBuffer> buffers;
    auto append = [&](EditorTab& doc) {
        auto* uri = g_file_get_uri(doc.file);
        auto& editor = doc.editor;
        buffers.push_back({uri, std::string(static_cast<const char*>(editor.CharacterPointer()), editor.Length())});
        g_free(uri);
    };
    append(tab);
    auto* book = notebook(frame);
    for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
    {
        auto* other = tabAt(book, i);
        if (other != &tab && other->file && other->editor.Lexer() == 3 && g_file_is_native(other->file))
            append(*other);
    }
    auto pos = tab.editor.CurrentPos();
    auto line = tab.editor.LineFromPosition(pos);
    auto column = tab.editor.CountCodeUnits(tab.editor.PositionFromLine(line), pos);
    SourceLocation destination;
    auto* client = static_cast<ClangLookup*>(g_object_get_data(G_OBJECT(frame), "clang-client"));
    std::string_view command = g_action_get_name(G_ACTION(action));
    auto kind = command == "corresponding" ? LookupKind::CorrespondingFile :
        command == "references" ? LookupKind::References : LookupKind::Definition;
    bool found = client->lookup(GTK_WINDOW(frame), path, std::move(buffers), line, column,
        kind, destination);
    g_free(path);
    if (found)
    {
        auto* file = g_file_new_for_uri(destination.uri.c_str());
        auto from = location(tab);
        if (g_str_equal(g_action_get_name(G_ACTION(action)), "peek"))
        {
            std::string source;
            bool available = false;
            for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
            {
                auto* doc = tabAt(book, i);
                if (doc->file && g_file_equal(file, doc->file))
                {
                    source.assign(static_cast<const char*>(doc->editor.CharacterPointer()), doc->editor.Length());
                    available = true;
                    break;
                }
            }
            if (!available)
            {
                Encoding encoding;
                available = loadText(file, source, encoding, nullptr, nullptr);
            }
            char* name = g_file_get_parse_name(file);
            bool open = available && peekDefinition(GTK_WINDOW(frame), name, source, destination.line);
            g_free(name);
            if (!open)
            {
                g_object_unref(file);
                return;
            }
        }
        trail(frame).travelling = true;
        showWindow(gtk_window_get_application(GTK_WINDOW(frame)), file);
        auto* target = currentTab(frame);
        if (target && target->file && g_file_equal(file, target->file))
        {
            auto start = target->editor.PositionFromLine(destination.line);
            auto end = target->editor.LineEndPosition(destination.line);
            auto length = target->editor.CountCodeUnits(start, end);
            revealPosition(target->editor, target->editor.PositionRelativeCodeUnits(start,
                std::clamp<Scintilla::Position>(destination.character, 0, length)));
        }
        trail(frame).travelling = false;
        if (target)
            trail(frame).record(std::move(from), location(*target));
        g_object_unref(file);
    }
}

void codeReview(GSimpleAction* action, GVariant*, gpointer data)
{
    auto* frame = GTK_WIDGET(data);
    auto* folder = workspaceFolder(workspacePane(frame));
    auto* file = currentTab(frame)->file;
    showCodeReview(GTK_WINDOW(frame), folder, file, g_str_equal(g_action_get_name(G_ACTION(action)), "build-project"), [](GtkApplication* app, GFile* file, int line) {
        showWindow(app, file);
        auto* tab = currentTab(gtk_application_get_active_window(app));
        if (tab && tab->file && g_file_equal(file, tab->file))
            revealPosition(tab->editor, tab->editor.PositionFromLine(std::clamp<Scintilla::Line>(line - 1, 0, tab->editor.LineCount() - 1)));
    });
}

void dependencies(GSimpleAction*, GVariant*, gpointer data)
{
    auto* frame = GTK_WIDGET(data);
    auto* tab = currentTab(frame);
    char* path = tab->file ? g_file_get_path(tab->file) : nullptr;
    if (!path)
        return;
    std::filesystem::path active(path);
    g_free(path);
    auto* folder = workspaceFolder(workspacePane(frame));
    char* directory = folder ? g_file_get_path(folder) : nullptr;
    auto root = directory ? std::filesystem::path(directory) : active.parent_path();
    g_free(directory);
    auto relative = active.lexically_relative(root);
    if (relative.empty() || *relative.begin() == "..")
        root = active.parent_path();
    Includes::Buffers edits;
    auto* book = notebook(frame);
    for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
    {
        auto* doc = tabAt(book, i);
        char* name = doc->file && doc->editor.Modify() ? g_file_get_path(doc->file) : nullptr;
        if (name)
            edits.emplace(Includes::Key(name), std::string(static_cast<const char*>(doc->editor.CharacterPointer()), doc->editor.Length()));
        g_free(name);
    }
    auto chosen = chooseDependency(GTK_WINDOW(frame), root, active, std::move(edits));
    if (!chosen.empty())
    {
        auto* file = g_file_new_for_path(chosen.c_str());
        showWindow(gtk_window_get_application(GTK_WINDOW(frame)), file);
        g_object_unref(file);
    }
}

void navigateChangedFile(GSimpleAction* action, GVariant*, gpointer data)
{
    auto& tab = *currentTab(data);
    navigateWorkspaceChange(workspacePane(tab.frame), tab.file, g_str_equal(g_action_get_name(G_ACTION(action)), "previous-changed-file"));
}

void navigateChange(GSimpleAction* action, GVariant*, gpointer data)
{
    auto& window = *currentTab(data);
    auto from = location(window);
    window.git->navigate(g_str_equal(g_action_get_name(G_ACTION(action)), "previous-change"));
    trail(window.frame).record(std::move(from), location(window));
    gtk_widget_grab_focus(window.widget);
}

void printTab(GSimpleAction* action, GVariant*, gpointer data)
{
    auto& tab = *currentTab(data);
    if (g_str_equal(g_action_get_name(G_ACTION(action)), "page-setup"))
    {
        auto* current = Preferences::get().pageSetup();
        auto* setup = gtk_print_run_page_setup_dialog(GTK_WINDOW(tab.frame), current, nullptr);
        Preferences::get().setPageSetup(setup);
        g_object_unref(setup);
        g_object_unref(current);
        return;
    }
    auto* name = tab.file ? g_file_get_parse_name(tab.file) : g_strdup(tab.recoveredName.c_str());
    GError* error = nullptr;
    printDocument(GTK_WINDOW(tab.frame), tab.editor, name, nullptr, &error, g_str_equal(g_action_get_name(G_ACTION(action)), "print-now"));
    if (error)
    {
        auto* dialog = gtk_message_dialog_new(GTK_WINDOW(tab.frame), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
            GTK_BUTTONS_CLOSE, "%s", error->message);
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        g_error_free(error);
    }
    g_free(name);
}

void newDocument(GSimpleAction* action, GVariant*, gpointer data)
{
    auto& source = *currentTab(data);
    showWindow(gtk_window_get_application(GTK_WINDOW(source.frame)), nullptr);
    if (!g_str_equal(g_action_get_name(G_ACTION(action)), "new-copy"))
        return;

    auto& copy = *currentTab(data);
    auto& editor = copy.editor;
    auto& original = source.editor;
    auto text = original.StringOfRange({0, original.Length()});
    auto* name = source.file ? g_file_get_basename(source.file) :
        g_strdup(source.recoveredName.empty() ? "Untitled" : source.recoveredName.c_str());
    copy.recoveredName = std::string("Copy of ") + name;
    g_free(name);
    copy.unsavedCopy = true;
    copy.encoding = source.encoding;
    copy.encodingExplicit = copy.indentExplicit = copy.eolExplicit = true;
    copy.languageOverride = source.language;
    editor.SetEOLMode(original.EOLMode());
    editor.SetTabWidth(original.TabWidth());
    editor.SetIndent(original.Indent());
    editor.SetUseTabs(original.UseTabs());
    editor.SetUndoCollection(false);
    editor.AddText(text.size(), text.data());
    editor.SetUndoCollection(true);
    editor.EmptyUndoBuffer();
    editor.SetSavePoint();
    setFileLanguage(copy);
    editor.SetSel(original.Anchor(), original.CurrentPos());
    editor.SetFirstVisibleLine(original.FirstVisibleLine());
    editor.SetXOffset(original.XOffset());
    updateTitle(copy);
    updatePosition(copy);
    syncViewActions(copy);
    scheduleDraft(copy);
}

void goToLine(GSimpleAction*, GVariant*, gpointer data)
{
    auto& window = *currentTab(data);
    auto* dialog = gtk_dialog_new_with_buttons("Go to Line", GTK_WINDOW(window.frame), GTK_DIALOG_MODAL,
        "_Cancel", GTK_RESPONSE_CANCEL, "_Go", GTK_RESPONSE_ACCEPT, nullptr);
    auto* line = gtk_spin_button_new_with_range(1, window.editor.LineCount(), 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(line), window.editor.LineFromPosition(window.editor.CurrentPos()) + 1);
    gtk_entry_set_activates_default(GTK_ENTRY(line), TRUE);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    auto* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(row), 12);
    auto range = "_Line (1–" + std::to_string(window.editor.LineCount()) + ")";
    auto* label = gtk_label_new_with_mnemonic(range.c_str());
    gtk_label_set_mnemonic_widget(GTK_LABEL(label), line);
    gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), line, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), row);
    gtk_widget_show_all(row);
    gtk_editable_select_region(GTK_EDITABLE(line), 0, -1);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT)
    {
        gtk_spin_button_update(GTK_SPIN_BUTTON(line));
        auto target = static_cast<Scintilla::Line>(gtk_spin_button_get_value(GTK_SPIN_BUTTON(line)));
        auto from = location(window);
        revealPosition(window.editor, window.editor.PositionFromLine(std::min(target, window.editor.LineCount()) - 1));
        trail(window.frame).record(std::move(from), location(window));
    }
    gtk_widget_destroy(dialog);
    gtk_widget_grab_focus(window.widget);
}

void setChooserFolder(GtkFileChooser* chooser, EditorTab& tab)
{
    auto* parent = tab.file ? g_file_get_parent(tab.file) : nullptr;
    auto* folder = parent ? parent : workspaceFolder(workspacePane(tab.frame));
    if (folder)
        gtk_file_chooser_set_current_folder_file(chooser, folder, nullptr);
    g_clear_object(&parent);
}

void chooseFile(GSimpleAction*, GVariant*, gpointer data)
{
    auto& window = *currentTab(data);
    auto* dialog = gtk_file_chooser_dialog_new("Open file", GTK_WINDOW(window.frame),
        GTK_FILE_CHOOSER_ACTION_OPEN, "_Cancel", GTK_RESPONSE_CANCEL, "_Open", GTK_RESPONSE_ACCEPT, nullptr);
    setChooserFolder(GTK_FILE_CHOOSER(dialog), window);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dialog), TRUE);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT)
    {
        auto* files = gtk_file_chooser_get_files(GTK_FILE_CHOOSER(dialog));
        for (auto* node = files; node; node = node->next)
            showWindow(gtk_window_get_application(GTK_WINDOW(window.frame)), G_FILE(node->data));
        g_slist_free_full(files, g_object_unref);
    }
    gtk_widget_destroy(dialog);
}

bool saveDocument(EditorTab& window, bool saveAs, bool automatic = false)
{
    if (window.saving) return false;
    window.saving = true;
    struct Reset { bool& saving; ~Reset() { saving = false; } } reset{window.saving};
    GFile* destination = nullptr;
    if (saveAs || window.needsSaveAs || !window.file)
    {
        auto* dialog = gtk_file_chooser_dialog_new("Save As", GTK_WINDOW(window.frame),
            GTK_FILE_CHOOSER_ACTION_SAVE, "_Cancel", GTK_RESPONSE_CANCEL, "_Save", GTK_RESPONSE_ACCEPT, nullptr);
        auto* chooser = GTK_FILE_CHOOSER(dialog);
        gtk_file_chooser_set_do_overwrite_confirmation(chooser, TRUE);
        if (window.needsSaveAs)
        {
            auto* parent = g_file_get_parent(window.file);
            if (parent) gtk_file_chooser_set_current_folder_file(chooser, parent, nullptr);
            g_clear_object(&parent);
            auto* name = g_file_get_basename(window.file);
            gtk_file_chooser_set_current_name(chooser, name);
            g_free(name);
        }
        else if (window.file)
            gtk_file_chooser_set_file(chooser, window.file, nullptr);
        else
            setChooserFolder(chooser, window);
        if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT)
            destination = gtk_file_chooser_get_file(chooser);
        gtk_widget_destroy(dialog);
        if (!destination)
            return false;
    }
    else
        destination = G_FILE(g_object_ref(window.file));

    auto* book = notebook(window.frame);
    for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
    {
        auto* other = tabAt(book, i);
        if (other != &window && other->file && g_file_equal(other->file, destination))
        {
            auto* dialog = gtk_message_dialog_new(GTK_WINDOW(window.frame), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO,
                GTK_BUTTONS_CLOSE, "That file is already open in another tab.");
            gtk_dialog_run(GTK_DIALOG(dialog));
            gtk_widget_destroy(dialog);
            g_object_unref(destination);
            return false;
        }
    }
    const auto length = window.editor.Length();
    std::string contents(length + 1, '\0');
    window.editor.GetText(length + 1, contents.data());
    GError* error = nullptr;
    gchar* newEtag = nullptr;
    const char* expected = window.file && g_file_equal(destination, window.file) ? window.etag : nullptr;
    contents.resize(length);
    auto rules = fileRules(destination);
    if (window.indentExplicit)
    {
        rules.tabWidth = window.editor.TabWidth();
        rules.indent = window.editor.Indent();
        rules.useTabs = window.editor.UseTabs();
    }
    if (window.eolExplicit)
        rules.eol = window.editor.EOLMode();
    auto edits = prepareSave(contents, rules, rules.eol.value_or(window.editor.EOLMode()), window.editor);
    auto outputEncoding = (!window.file || window.needsSaveAs) && !window.encodingExplicit && rules.encoding ?
        *rules.encoding : window.encoding;
    if (expected && !window.watch->matchesDisk())
        g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_WRONG_ETAG, "The file changed on disk. Reload it or use Save As.");
    if (error || !encodeFile(contents, outputEncoding, &error) ||
        !g_file_replace_contents(destination, contents.data(), contents.size(), expected, FALSE,
                                 G_FILE_CREATE_NONE, &newEtag, nullptr, &error))
    {
        if (automatic)
        {
            window.autoSaveError = error->message;
            updatePosition(window);
        }
        else
        {
            auto* dialog = gtk_message_dialog_new(GTK_WINDOW(window.frame), GTK_DIALOG_MODAL,
                GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "Could not save the file: %s", error->message);
            gtk_dialog_run(GTK_DIALOG(dialog));
            gtk_widget_destroy(dialog);
        }
        g_error_free(error);
        g_object_unref(destination);
        return false;
    }
    const bool renamed = !window.file || !g_file_equal(destination, window.file);
    g_clear_object(&window.file);
    window.file = destination;
    g_free(window.etag);
    window.etag = newEtag;
    bool protectedTab = window.editor.ReadOnly();
    window.editor.SetReadOnly(false);
    edits.apply(window.editor);
    window.editor.SetReadOnly(protectedTab);
    window.autoSaveError.clear();
    window.unsavedCopy = false;
    window.needsSaveAs = false;
    window.encoding = window.savedEncoding = outputEncoding;
    if (window.encodingExplicit || window.reloadEncoding)
        window.reloadEncoding = outputEncoding;
    window.digest = contentDigest(contents);
    window.watch->reset(window.file, window.etag, window.digest);
    if (renamed)
    {
        if (window.languageOverride) Preferences::get().setSyntaxLanguage(window.file, window.languageOverride);
        else loadSyntaxOverride(window);
        setFileLanguage(window);
        if (currentTab(window.frame) == &window)
            syncViewActions(window);
        applyIndentSettings(window.editor, rules);
        window.git->setFile(window.file);
    }
    else
        window.git->refresh(true);
    window.editor.SetSavePoint();
    refreshWorkspaceStatus(workspacePane(window.frame));
    Preferences::get().remember("files", window.file);
    Preferences::get().setBookmarks(window.file, bookmarkLines(window.editor));
    window.recoveredName.clear();
    snapshot(window);
    updateTitle(window);
    return true;
}

void autoSave(EditorTab& tab)
{
    if (tab.file && !tab.needsSaveAs && !tab.closing && !tab.saving && tab.modified() &&
        Preferences::get().flag("auto-save", false) && !gtk_widget_in_destruction(tab.frame))
        saveDocument(tab, false, true);
}

void save(GSimpleAction* action, GVariant*, gpointer data)
{
    saveDocument(*currentTab(data), g_str_equal(g_action_get_name(G_ACTION(action)), "save-as"));
}

void syncLaunchActions(GtkWidget* frame)
{
    auto commands = Preferences::get().launchCommands();
    for (size_t i = 0; i < commands.size(); ++i)
    {
        auto name = "launch-" + std::to_string(i);
        auto* action = g_action_map_lookup_action(G_ACTION_MAP(frame), name.c_str());
        g_simple_action_set_enabled(G_SIMPLE_ACTION(action), !commands[i].command.empty());
    }
}

void launchAction(GSimpleAction* action, GVariant*, gpointer data)
{
    auto* frame = GTK_WIDGET(data);
    auto name = std::string(g_action_get_name(G_ACTION(action)));
    if (name == "configure-launch")
    {
        configureLaunchers(GTK_WINDOW(frame));
        syncLaunchActions(frame);
        return;
    }
    auto& tab = *currentTab(data);
    std::string command;
    if (g_ascii_isdigit(name.back()))
    {
        command = Preferences::get().launchCommands()[name.back() - '0'].command;
        if (command.empty())
            return;
        bool needsFile = command.find("$(TAB_PATH)") != command.npos || command.find("$(TAB_EXT)") != command.npos ||
                         command.find("$(TAB_NAME)") != command.npos;
        if (needsFile && (!tab.file || tab.modified()) && !saveDocument(tab, false))
            return;
    }
    auto* path = tab.file ? g_file_get_path(tab.file) : nullptr;
    auto* workspace = workspaceFolder(workspacePane(frame));
    auto* root = workspace ? g_file_get_path(workspace) : nullptr;
    std::filesystem::path file = path ? path : "";
    std::filesystem::path directory = file.parent_path();
    if (directory.empty())
        directory = root ? std::filesystem::path(root) : std::filesystem::current_path();
    g_free(path);
    g_free(root);
    launchTool(GTK_WINDOW(frame), name, command, file, directory, tab.editor);
}

void saveAll(GSimpleAction*, GVariant*, gpointer data)
{
    auto* book = notebook(GTK_WIDGET(data));
    int active = gtk_notebook_get_current_page(book);
    for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
    {
        auto* tab = tabAt(book, i);
        if (!tab->modified())
            continue;
        gtk_notebook_set_current_page(book, i);
        if (!saveDocument(*tab, false))
            return;
    }
    gtk_notebook_set_current_page(book, active);
}

bool reloadBuffer(EditorTab& tab, std::optional<Encoding> hint, bool following)
{
    std::string text;
    Encoding encoding;
    gchar* tag = nullptr;
    GError* error = nullptr;
    std::string digest;
    if (!loadText(tab.file, text, encoding, &tag, &error, &digest, hint))
    {
        if (following)
        {
            g_clear_error(&error);
            g_free(tag);
            return false;
        }
        auto* dialog = gtk_message_dialog_new(GTK_WINDOW(tab.frame), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
            GTK_BUTTONS_CLOSE, "%s", error->message);
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        g_error_free(error);
        g_free(tag);
        return false;
    }
    auto caret = tab.editor.CurrentPos();
    auto marks = bookmarkLines(tab.editor);
    bool protectedTab = tab.editor.ReadOnly();
    tab.editor.SetReadOnly(false);
    auto length = static_cast<size_t>(tab.editor.Length());
    bool append = following && text.starts_with(std::string_view(static_cast<const char*>(tab.editor.CharacterPointer()), length));
    if (append)
        tab.editor.AppendText(text.size() - length, text.data() + length);
    else
    {
        tab.editor.ClearAll();
        tab.editor.AddText(text.size(), text.data());
    }
    if (!append || length == 0)
        setFileLanguage(tab);
    tab.editor.SetEOLMode(detectEndOfLine(text));
    applyIndentSettings(tab.editor, fileRules(tab.file));
    tab.editor.EmptyUndoBuffer();
    tab.editor.SetSavePoint();
    tab.editor.GotoPos(following ? tab.editor.Length() : std::min(caret, tab.editor.Length()));
    if (following)
        tab.editor.ScrollCaret();
    if (!append)
        restoreBookmarks(tab.editor, marks);
    tab.editor.SetReadOnly(protectedTab);
    g_free(tab.etag);
    tab.etag = tag;
    tab.encoding = tab.savedEncoding = encoding;
    tab.reloadEncoding = hint;
    tab.indentExplicit = false;
    tab.eolExplicit = false;
    tab.digest = std::move(digest);
    tab.watch->reset(tab.file, tab.etag, tab.digest);
    tab.git->refresh(true);
    snapshot(tab);
    return true;
}

void reload(GSimpleAction* action, GVariant*, gpointer data)
{
    auto& tab = *currentTab(data);
    if (!tab.file)
        return;
    auto hint = tab.reloadEncoding;
    if (action && g_str_equal(g_action_get_name(G_ACTION(action)), "reload-as"))
    {
        auto* dialog = gtk_dialog_new_with_buttons("Reload with Encoding", GTK_WINDOW(tab.frame), GTK_DIALOG_MODAL,
            "_Cancel", GTK_RESPONSE_CANCEL, "_Reload", GTK_RESPONSE_ACCEPT, nullptr);
        auto* choices = gtk_combo_box_text_new();
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(choices), "Automatic (detect encoding)");
        const auto& encodings = availableEncodings(true);
        int selected = 0;
        for (size_t i = 0; i < std::size(encodings); ++i)
        {
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(choices), encodingName(encodings[i]));
            if (hint == encodings[i])
                selected = i + 1;
        }
        gtk_combo_box_set_active(GTK_COMBO_BOX(choices), selected);
        gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), choices);
        gtk_widget_show_all(dialog);
        auto response = gtk_dialog_run(GTK_DIALOG(dialog));
        selected = gtk_combo_box_get_active(GTK_COMBO_BOX(choices));
        gtk_widget_destroy(dialog);
        if (response != GTK_RESPONSE_ACCEPT)
            return;
        hint = selected > 0 ? std::optional(encodings[selected - 1]) : std::nullopt;
    }
    if (tab.modified())
    {
        auto* dialog = gtk_message_dialog_new(GTK_WINDOW(tab.frame), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
            GTK_BUTTONS_NONE, "Discard local edits and reload this tab from disk?");
        gtk_dialog_add_buttons(GTK_DIALOG(dialog), "_Cancel", GTK_RESPONSE_CANCEL, "_Reload", GTK_RESPONSE_ACCEPT, nullptr);
        auto response = gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        if (response != GTK_RESPONSE_ACCEPT)
            return;
    }
    reloadBuffer(tab, hint, tab.following);
}

void recent(GSimpleAction* action, GVariant*, gpointer data)
{
    auto& tab = *currentTab(data);
    bool folders = g_str_equal(g_action_get_name(G_ACTION(action)), "recent-folders");
    auto& prefs = Preferences::get();
    std::vector<RecentItem<std::string>> entries;
    auto* dialog = gtk_dialog_new_with_buttons(folders ? "Recent Folders" : "Open Recent", GTK_WINDOW(tab.frame),
        GTK_DIALOG_MODAL, "_Cancel", GTK_RESPONSE_CANCEL, "_Open", GTK_RESPONSE_ACCEPT, nullptr);
    auto* list = gtk_list_box_new();
    g_signal_connect(list, "style-updated", G_CALLBACK(+[](GtkWidget* list, gpointer) {
        auto* style = gtk_widget_get_style_context(list);
        if (editorUsesDarkTheme())
            gtk_style_context_add_class(style, "revpad-dark-recents");
        else
            gtk_style_context_remove_class(style, "revpad-dark-recents");
    }), nullptr);
    auto* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_container_add(GTK_CONTAINER(scroll), list);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), scroll, TRUE, TRUE, 0);
    constexpr int pinResponse = 1, clearResponse = 2, removeResponse = 3;
    gtk_dialog_add_button(GTK_DIALOG(dialog), "Toggle _Pin", pinResponse);
    gtk_dialog_add_button(GTK_DIALOG(dialog), "_Remove from List", removeResponse);
    gtk_dialog_add_button(GTK_DIALOG(dialog), "_Clear List", clearResponse);
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_BROWSE);
    gtk_list_box_set_header_func(GTK_LIST_BOX(list), +[](GtkListBoxRow* row, GtkListBoxRow* before, gpointer) {
        auto group = g_object_get_data(G_OBJECT(row), "recent-group");
        if (before && group == g_object_get_data(G_OBJECT(before), "recent-group"))
        {
            gtk_list_box_row_set_header(row, nullptr);
            return;
        }
        auto* heading = gtk_label_new(group ? "Folders" : "Files");
        gtk_widget_set_halign(heading, GTK_ALIGN_START);
        gtk_style_context_add_class(gtk_widget_get_style_context(heading), GTK_STYLE_CLASS_TITLE);
        auto* header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_box_pack_start(GTK_BOX(header), heading, FALSE, FALSE, 0);
        auto* divider = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
        gtk_widget_set_valign(divider, GTK_ALIGN_CENTER);
        gtk_box_pack_start(GTK_BOX(header), divider, TRUE, TRUE, 0);
        gtk_widget_show_all(header);
        gtk_list_box_row_set_header(row, header);
    }, nullptr, nullptr);
    auto refresh = [&](const std::string& selected) {
        auto* children = gtk_container_get_children(GTK_CONTAINER(list));
        for (auto* child = children; child; child = child->next)
            gtk_widget_destroy(GTK_WIDGET(child->data));
        g_list_free(children);
        entries = prefs.recentItems(folders);
        int index = 0;
        for (const auto& entry : entries)
        {
            auto* file = g_file_new_for_uri(entry.path.c_str());
            auto* name = g_file_get_parse_name(file);
            auto* label = gtk_label_new((std::string(entry.pinned ? "★  " : "") + name).c_str());
            gtk_widget_set_halign(label, GTK_ALIGN_START);
            auto* row = gtk_list_box_row_new();
            g_object_set_data(G_OBJECT(row), "recent-group", GINT_TO_POINTER(entry.folder));
            gtk_container_add(GTK_CONTAINER(row), label);
            gtk_container_add(GTK_CONTAINER(list), row);
            g_free(name);
            g_object_unref(file);
            auto rowIndex = static_cast<int>(&entry - entries.data());
            if (entry.path == selected)
                index = rowIndex;
        }
        gtk_widget_show_all(list);
        gtk_list_box_select_row(GTK_LIST_BOX(list), gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), index));
        for (int response : {int(GTK_RESPONSE_ACCEPT), pinResponse, clearResponse, removeResponse})
            gtk_dialog_set_response_sensitive(GTK_DIALOG(dialog), response, !entries.empty());
    };
    refresh({});
    gtk_window_set_default_size(GTK_WINDOW(dialog), 540, 320);
    g_signal_connect(list, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow*, gpointer d) {
        gtk_dialog_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    }), dialog);
    gtk_widget_show_all(dialog);
    GFile* chosen = nullptr;
    while (true)
    {
        int response = gtk_dialog_run(GTK_DIALOG(dialog));
        auto* row = gtk_list_box_get_selected_row(GTK_LIST_BOX(list));
        if (response == clearResponse)
        {
            prefs.clearRecent("folders");
            if (!folders) prefs.clearRecent("files");
            refresh({});
        }
        else if (row && response == removeResponse)
        {
            auto index = static_cast<size_t>(gtk_list_box_row_get_index(row));
            prefs.forgetRecent(entries[index].folder ? "folders" : "files", entries[index].path);
            std::string next;
            if (index + 1 < entries.size())
                next = entries[index + 1].path;
            else if (index > 0)
                next = entries[index - 1].path;
            refresh(next);
        }
        else if (row && response == pinResponse)
        {
            const auto entry = entries[gtk_list_box_row_get_index(row)];
            prefs.setPinned(entry.folder ? "folders" : "files", entry.path, !entry.pinned);
            refresh(entry.path);
        }
        else
        {
            if (row && response == GTK_RESPONSE_ACCEPT)
            {
                const auto& entry = entries[gtk_list_box_row_get_index(row)];
                chosen = g_file_new_for_uri(entry.path.c_str());
                if (!g_file_query_exists(chosen, nullptr))
                {
                    prefs.forgetRecent(entry.folder ? "folders" : "files", entry.path);
                    g_clear_object(&chosen);
                    refresh({});
                    continue;
                }
            }
            break;
        }
    }
    gtk_widget_destroy(dialog);
    if (chosen)
    {
        showWindow(gtk_window_get_application(GTK_WINDOW(tab.frame)), chosen);
        g_object_unref(chosen);
    }
}

bool cancelClose(EditorTab& window)
{
    window.keepDraft = false;
    autoSave(window);
    if (!window.modified())
        return FALSE;
    auto* dialog = gtk_message_dialog_new(GTK_WINDOW(window.frame), GTK_DIALOG_MODAL,
        GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "Save changes to %s before closing?", gtk_label_get_text(GTK_LABEL(window.tabLabel)));
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "_Discard", GTK_RESPONSE_NO, "_Keep Draft", GTK_RESPONSE_APPLY, "_Cancel", GTK_RESPONSE_CANCEL,
        "_Save", GTK_RESPONSE_YES, nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_YES);
    auto response = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    if (response == GTK_RESPONSE_APPLY)
    {
        window.keepDraft = snapshot(window);
        return !window.keepDraft;
    }
    return !(response == GTK_RESPONSE_NO || (response == GTK_RESPONSE_YES && saveDocument(window, false)));
}

bool finishClose(EditorTab& tab)
{
    if (tab.file)
        Preferences::get().setBookmarks(tab.file, bookmarkLines(tab.editor));
    if (tab.keepDraft)
        return true;
    GError* error = nullptr;
    if (removeDraft(tab.draftPath, &error))
        return true;
    tab.draftError = error->message;
    g_error_free(error);
    updatePosition(tab);
    return false;
}

struct ClosedTab
{
    std::string uri, draftPath;
    Scintilla::Position anchor, caret;
    Scintilla::Line firstVisible;
};

using ClosedTabs = std::vector<ClosedTab>;

ClosedTabs& closedTabs(GtkWidget* frame)
{
    return *static_cast<ClosedTabs*>(g_object_get_data(G_OBJECT(frame), "closed-tabs"));
}

void syncReopen(GtkWidget* frame)
{
    auto* action = g_action_map_lookup_action(G_ACTION_MAP(frame), "reopen");
    g_simple_action_set_enabled(G_SIMPLE_ACTION(action), !closedTabs(frame).empty());
}

enum class MissingFile { Report, Ask, NewTab };
void openDocument(GtkApplication* app, GFile* file, const Draft* draft, MissingFile missing = MissingFile::Report);

void reopen(GSimpleAction*, GVariant*, gpointer data)
{
    auto* frame = GTK_WIDGET(data);
    auto& closed = closedTabs(frame);
    if (closed.empty())
        return;
    auto entry = std::move(closed.back());
    closed.pop_back();
    syncReopen(frame);
    auto* file = entry.uri.empty() ? nullptr : g_file_new_for_uri(entry.uri.c_str());
    auto* app = gtk_window_get_application(GTK_WINDOW(frame));
    auto drafts = entry.draftPath.empty() ? std::vector<Draft>{} : readDrafts();
    auto draft = std::find_if(drafts.begin(), drafts.end(), [&](const Draft& d) { return d.path == entry.draftPath; });
    if (draft != drafts.end())
        openDocument(app, file, &*draft);
    else if (file)
        showWindow(app, file);
    auto* tab = currentTab(frame);
    if (tab && ((file && tab->file && g_file_equal(file, tab->file)) ||
                (!entry.draftPath.empty() && tab->draftPath == entry.draftPath)))
    {
        auto length = tab->editor.Length();
        tab->editor.SetSel(std::min(entry.anchor, length), std::min(entry.caret, length));
        tab->editor.SetFirstVisibleLine(entry.firstVisible);
    }
    g_clear_object(&file);
}

void removeTab(EditorTab& tab, bool remember)
{
    tab.closing = true;
    auto* book = notebook(tab.frame);
    if (gtk_notebook_get_n_pages(book) == 1)
    {
        g_object_set_data(G_OBJECT(book), "untitled-count", nullptr);
        showWindow(gtk_window_get_application(GTK_WINDOW(tab.frame)), nullptr);
    }
    if (remember || tab.keepDraft)
    {
        auto& closed = closedTabs(tab.frame);
        closed.push_back({location(tab).uri, tab.keepDraft ? tab.draftPath : "", tab.editor.Anchor(),
                          tab.editor.CurrentPos(), tab.editor.FirstVisibleLine()});
        syncReopen(tab.frame);
    }
    gtk_widget_destroy(tab.page);
}

bool closeTab(EditorTab& tab)
{
    if (gtk_notebook_get_n_pages(notebook(tab.frame)) == 1 && !tab.file && !tab.modified() &&
        tab.draftPath.empty() && tab.waiters.empty() && tab.editor.Length() == 0 &&
        !tab.editor.CanUndo() && !tab.editor.CanRedo())
        return true;
    if (cancelClose(tab) || !finishClose(tab))
        return false;
    removeTab(tab, tab.file != nullptr);
    return true;
}

void deleteFile(GSimpleAction*, GVariant*, gpointer data)
{
    auto& tab = *currentTab(data);
    if (!tab.file) return;
    auto* parent = GTK_WINDOW(tab.frame);
    auto* name = g_file_get_parse_name(tab.file);
    auto* dialog = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
        GTK_BUTTONS_NONE, "Move %s to the Trash?", name);
    g_free(name);
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "_Cancel", GTK_RESPONSE_CANCEL, "_Move to Trash", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
    auto response = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    if (response != GTK_RESPONSE_ACCEPT || cancelClose(tab))
        return;
    GError* error = nullptr;
    if (!g_file_trash(tab.file, nullptr, &error))
    {
        tab.keepDraft = false;
        dialog = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE,
            "%s", error->message);
        g_error_free(error);
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        return;
    }
    auto uri = location(tab).uri;
    Preferences::get().forgetRecent("files", uri);
    auto& closed = closedTabs(tab.frame);
    std::erase_if(closed, [&](const ClosedTab& entry) { return entry.uri == uri && entry.draftPath.empty(); });
    syncReopen(tab.frame);
    if (finishClose(tab))
        removeTab(tab, false);
}

void closeOtherTabs(EditorTab& keep)
{
    auto* book = notebook(keep.frame);
    for (int i = gtk_notebook_get_n_pages(book) - 1; i >= 0; --i)
    {
        auto* tab = tabAt(book, i);
        if (tab == &keep)
            continue;
        gtk_notebook_set_current_page(book, i);
        if (!closeTab(*tab))
            return;
    }
}

void selectOpenTab(GtkWindow* parent, GtkNotebook* book)
{
    std::vector<ChoiceRow> rows;
    auto* pages = g_ptr_array_new_with_free_func(g_object_unref);
    for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
    {
        auto* tab = tabAt(book, i);
        char* path = tab->file ? g_file_get_parse_name(tab->file) : nullptr;
        rows.push_back({gtk_label_get_text(GTK_LABEL(tab->tabLabel)), path ? path : ""});
        g_free(path);
        g_ptr_array_add(pages, g_object_ref(tab->page));
    }
    int selected = chooseRow(parent, "Open Tabs", "Find an open document", "_Switch", rows,
                             gtk_notebook_get_current_page(book));
    if (selected >= 0)
    {
        int page = gtk_notebook_page_num(book, GTK_WIDGET(g_ptr_array_index(pages, selected)));
        if (page >= 0)
            gtk_notebook_set_current_page(book, page);
    }
    g_ptr_array_unref(pages);
}

void tabCommand(GSimpleAction* action, GVariant* parameter, gpointer data)
{
    auto* book = notebook(GTK_WIDGET(data));
    std::string_view command = g_action_get_name(G_ACTION(action));
    if (command == "select-tab")
    {
        int number = g_variant_get_int32(parameter);
        int count = gtk_notebook_get_n_pages(book);
        if (number == 9 || (number >= 1 && number <= count))
            gtk_notebook_set_current_page(book, number == 9 ? count - 1 : number - 1);
    }
    else if (command == "close")
        closeTab(*currentTab(data));
    else if (command == "tab-list")
        selectOpenTab(GTK_WINDOW(data), book);
    else if (command == "close-all")
    {
        for (int remaining = gtk_notebook_get_n_pages(book); remaining > 0; --remaining)
        {
            auto* tab = currentTab(data);
            if (!closeTab(*tab))
                break;
        }
    }
    else if (command == "close-others")
        closeOtherTabs(*currentTab(data));
    else
    {
        int count = gtk_notebook_get_n_pages(book);
        int delta = g_str_equal(g_action_get_name(G_ACTION(action)), "previous-tab") ? -1 : 1;
        gtk_notebook_set_current_page(book, (gtk_notebook_get_current_page(book) + count + delta) % count);
    }
}

std::string sessionId(EditorTab& tab)
{
    if (!tab.draftPath.empty() && (tab.keepDraft || tab.modified()))
        return "revpad-draft:" + tab.draftPath;
    return location(tab).uri;
}

void saveSession(GtkWidget* frame, EditorTab* selected)
{
    EditorSession session;
    if (auto* folder = workspaceFolder(workspacePane(frame)))
    {
        auto* uri = g_file_get_uri(folder);
        session.folder = uri;
        g_free(uri);
    }
    auto* book = notebook(frame);
    for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
    {
        auto& tab = *tabAt(book, i);
        auto uri = location(tab).uri;
        if (uri.empty() && !tab.keepDraft) continue;
        if (&tab == selected)
            session.active = tab.keepDraft ? sessionId(tab) : uri;
        auto& editor = tab.editor;
        SessionFile file{std::move(uri), editor.Anchor(), editor.CurrentPos(), editor.FirstVisibleLine(),
                         static_cast<int>(editor.SelectionMode()), editor.ScrollWidth(), editor.XOffset()};
        if (tab.keepDraft || !tab.modified()) file.undoHistory = sessionUndoHistory(editor);
        if (tab.keepDraft) file.draftPath = tab.draftPath;
        for (auto line = editor.ContractedFoldNext(0); line >= 0; line = editor.ContractedFoldNext(line + 1))
            file.folds.push_back(line);
        session.files.push_back(std::move(file));
    }
    Preferences::get().setSession(session);
}

void restoreSessionView(Scintilla::ScintillaCall& editor, const SessionFile& entry)
{
    if (!entry.folds.empty())
    {
        editor.Colourise(0, -1);
        for (auto line : entry.folds)
            if (line >= 0 && line < editor.LineCount() &&
                (editor.FoldLevel(line) & Scintilla::FoldLevel::HeaderFlag) != Scintilla::FoldLevel::None)
                editor.FoldLine(line, Scintilla::FoldAction::Contract);
    }
    editor.SetSelectionMode(static_cast<Scintilla::SelectionMode>(std::clamp(entry.selectionMode, 0, 3)));
    editor.SetAnchor(std::clamp<Scintilla::Position>(entry.anchor, 0, editor.Length()));
    editor.SetCurrentPos(std::clamp<Scintilla::Position>(entry.caret, 0, editor.Length()));
    editor.Cancel();
    if (entry.scrollWidth > 0 && editor.WrapMode() == Scintilla::Wrap::None)
    {
        editor.SetScrollWidth(entry.scrollWidth);
        editor.SetXOffset(std::max(0, entry.xOffset));
    }
    editor.SetFirstVisibleLine(std::max<gint64>(entry.firstVisible, 0));
}

void loadSession(GtkApplication* app, bool restoreFolder = true)
{
    auto session = Preferences::get().session();
    GtkWidget* placeholder = nullptr;
    if (auto* existing = gtk_application_get_active_window(app))
    {
        auto* book = notebook(GTK_WIDGET(existing));
        auto* tab = currentTab(existing);
        if (gtk_notebook_get_n_pages(book) == 1 && tab && !tab->file && !tab->modified() &&
            tab->draftPath.empty() && tab->editor.Length() == 0)
            placeholder = tab->page;
    }
    // Opening the files first avoids an extra blank tab when a workspace is restored.
    std::vector<GtkWidget*> documents;
    GtkWidget* activePage = nullptr;
    for (const auto& entry : session.files)
    {
        bool recovered = false;
        if (!entry.draftPath.empty())
        {
            if (auto* frame = gtk_application_get_active_window(app))
            {
                auto* book = notebook(GTK_WIDGET(frame));
                for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
                {
                    auto* tab = tabAt(book, i);
                    if (tab->draftPath != entry.draftPath) continue;
                    recovered = true;
                    if (session.active == sessionId(*tab)) activePage = tab->page;
                    documents.push_back(tab->page);
                    restoreSessionView(tab->editor, entry);
                    break;
                }
            }
        }
        if (recovered || entry.uri.empty()) continue;
        auto* file = g_file_new_for_uri(entry.uri.c_str());
        if (g_file_query_file_type(file, G_FILE_QUERY_INFO_NONE, nullptr) == G_FILE_TYPE_REGULAR)
        {
            showWindow(app, file);
            auto* frame = gtk_application_get_active_window(app);
            auto* tab = frame ? currentTab(frame) : nullptr;
            if (tab && tab->file && g_file_equal(file, tab->file))
            {
                documents.push_back(tab->page);
                if (session.active == entry.uri || (!entry.draftPath.empty() && session.active == "revpad-draft:" + entry.draftPath))
                    activePage = tab->page;
                if (!tab->modified())
                {
                    if (!tab->editor.CanUndo() && !tab->editor.CanRedo() && restoreSessionUndo(tab->editor, entry.undoHistory))
                        syncHistory(*tab);
                    restoreSessionView(tab->editor, entry);
                }
            }
        }
        g_object_unref(file);
    }
    if (restoreFolder && !session.folder.empty())
    {
        auto* folder = g_file_new_for_uri(session.folder.c_str());
        if (g_file_query_file_type(folder, G_FILE_QUERY_INFO_NONE, nullptr) == G_FILE_TYPE_DIRECTORY)
            showWindow(app, folder);
        g_object_unref(folder);
    }
    if (auto* frame = gtk_application_get_active_window(app))
    {
        auto* book = notebook(GTK_WIDGET(frame));
        if (placeholder && gtk_notebook_get_n_pages(book) > 1)
            gtk_widget_destroy(placeholder);
        if (documents.size() == static_cast<size_t>(gtk_notebook_get_n_pages(book)))
            for (size_t i = 0; i < documents.size(); ++i)
                gtk_notebook_reorder_child(book, documents[i], i);
        if (activePage)
            gtk_notebook_set_current_page(book, gtk_notebook_page_num(book, activePage));
    }
}

void sessionCommand(GSimpleAction* action, GVariant*, gpointer data)
{
    auto* frame = GTK_WIDGET(data);
    if (g_str_equal(g_action_get_name(G_ACTION(action)), "restore-session"))
        loadSession(gtk_window_get_application(GTK_WINDOW(frame)));
    else
    {
        const auto* key = g_action_get_name(G_ACTION(action));
        bool enabled = !Preferences::get().flag(key, g_str_equal(key, "save-session-drafts"));
        Preferences::get().setFlag(key, enabled);
        g_simple_action_set_state(action, g_variant_new_boolean(enabled));
    }
}

gboolean closeWindow(GtkWidget* frame, GdkEvent*, gpointer)
{
    auto* selected = currentTab(frame);
    auto* book = notebook(frame);
    for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
    {
        auto* tab = tabAt(book, i);
        if (tab->modified())
        {
            autoSave(*tab);
            if (!tab->modified()) continue;
            if ((!tab->file || Preferences::get().flag("save-session-drafts", true)) && snapshot(*tab))
            {
                tab->keepDraft = true;
                continue;
            }
            gtk_notebook_set_current_page(book, i);
            if (cancelClose(*tab))
                return TRUE;
        }
    }
    for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
        if (!finishClose(*tabAt(book, i)))
            return TRUE;
    auto& prefs = Preferences::get();
    auto* normal = static_cast<GdkRectangle*>(g_object_get_data(G_OBJECT(frame), "normal-size"));
    prefs.setNumber("window-width", normal->width);
    prefs.setNumber("window-height", normal->height);
    prefs.setFlag("maximized", gtk_window_is_maximized(GTK_WINDOW(frame)));
    auto* workspace = workspacePane(frame);
    if (gtk_widget_get_visible(workspace))
        prefs.setNumber("workspace-width", gtk_paned_get_position(GTK_PANED(gtk_widget_get_parent(workspace))));
    saveSession(frame, selected);
    return FALSE;
}

constexpr Scintilla::EndOfLine eolChoices[] = {Scintilla::EndOfLine::Lf, Scintilla::EndOfLine::CrLf, Scintilla::EndOfLine::Cr};

Encoding defaultEncoding()
{
    auto stored = Preferences::get().number("new-encoding", static_cast<int>(Encoding::Utf8));
    for (auto encoding : availableEncodings())
        if (static_cast<int>(encoding) == stored)
            return encoding;
    return Encoding::Utf8;
}

Scintilla::EndOfLine defaultEol()
{
    auto stored = Preferences::get().number("new-eol", static_cast<int>(Scintilla::EndOfLine::Lf));
    for (auto mode : eolChoices)
        if (static_cast<int>(mode) == stored)
            return mode;
    return Scintilla::EndOfLine::Lf;
}

void documentFormat(EditorTab& tab, bool defaults)
{
    auto* dialog = gtk_dialog_new_with_buttons(defaults ? "New Document Defaults" : "Document Format", GTK_WINDOW(tab.frame), GTK_DIALOG_MODAL,
        "_Cancel", GTK_RESPONSE_CANCEL, "_Apply", GTK_RESPONSE_ACCEPT, nullptr);
    auto* grid = gtk_grid_new();
    gtk_container_set_border_width(GTK_CONTAINER(grid), 12);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), grid);
    auto addChoice = [&](const char* title, int row) {
        auto* label = gtk_label_new_with_mnemonic(title);
        auto* combo = gtk_combo_box_text_new();
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_label_set_mnemonic_widget(GTK_LABEL(label), combo);
        gtk_grid_attach(GTK_GRID(grid), label, 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), combo, 1, row, 1, 1);
        return GTK_COMBO_BOX_TEXT(combo);
    };

    const auto& encodingChoices = availableEncodings();
    auto* encodings = addChoice("_Encoding", 0);
    bool allowAutomatic = !defaults && !tab.file;
    auto encoding = defaults ? defaultEncoding() : tab.encoding;
    if (allowAutomatic)
        gtk_combo_box_text_append_text(encodings, "Automatic (EditorConfig or new document default)");
    for (size_t i = 0; i < std::size(encodingChoices); ++i)
    {
        gtk_combo_box_text_append_text(encodings, encodingName(encodingChoices[i]));
        if (encodingChoices[i] == encoding)
            gtk_combo_box_set_active(GTK_COMBO_BOX(encodings), i + allowAutomatic);
    }
    if (allowAutomatic && !tab.encodingExplicit)
        gtk_combo_box_set_active(GTK_COMBO_BOX(encodings), 0);
    auto* endings = addChoice("_Line endings", 1);
    for (auto label : {"LF (Unix)", "CRLF (Windows)", "CR (classic Mac)"})
        gtk_combo_box_text_append_text(endings, label);
    for (int i = 0; i < 3; ++i)
        if (eolChoices[i] == (defaults ? defaultEol() : tab.editor.EOLMode()))
            gtk_combo_box_set_active(GTK_COMBO_BOX(endings), i);
    if (defaults)
    {
        gtk_widget_show_all(dialog);
        if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT)
        {
            auto& prefs = Preferences::get();
            prefs.setNumber("new-encoding", static_cast<int>(encodingChoices[gtk_combo_box_get_active(GTK_COMBO_BOX(encodings))]));
            prefs.setNumber("new-eol", static_cast<int>(eolChoices[gtk_combo_box_get_active(GTK_COMBO_BOX(endings))]));
        }
        gtk_widget_destroy(dialog);
        return;
    }
    auto addWidth = [&](const char* title, int row, int current, int minimum) {
        auto* label = gtk_label_new_with_mnemonic(title);
        auto* spin = gtk_spin_button_new_with_range(minimum, std::max(32, current), 1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), current);
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_label_set_mnemonic_widget(GTK_LABEL(label), spin);
        gtk_grid_attach(GTK_GRID(grid), label, 0, row, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), spin, 1, row, 1, 1);
        return GTK_SPIN_BUTTON(spin);
    };
    auto* width = addWidth("_Tab width", 2, tab.editor.TabWidth(), 1);
    auto* indent = addWidth("_Indent width (0 follows tab width)", 3, tab.editor.Indent(), 0);
    auto* tabs = gtk_check_button_new_with_mnemonic("Use tab _characters for indentation");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(tabs), tab.editor.UseTabs());
    gtk_grid_attach(GTK_GRID(grid), tabs, 0, 4, 2, 1);
    gtk_widget_show_all(dialog);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT)
    {
        auto mode = eolChoices[gtk_combo_box_get_active(GTK_COMBO_BOX(endings))];
        int choice = gtk_combo_box_get_active(GTK_COMBO_BOX(encodings)) - allowAutomatic;
        tab.encodingExplicit = choice >= 0;
        tab.encoding = tab.encodingExplicit ? encodingChoices[choice] : defaultEncoding();
        gtk_spin_button_update(width);
        gtk_spin_button_update(indent);
        tab.indentExplicit |= tab.editor.TabWidth() != gtk_spin_button_get_value_as_int(width) ||
                              tab.editor.Indent() != gtk_spin_button_get_value_as_int(indent) ||
                              tab.editor.UseTabs() != static_cast<bool>(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(tabs)));
        tab.eolExplicit |= mode != tab.editor.EOLMode();
        tab.editor.SetTabWidth(gtk_spin_button_get_value_as_int(width));
        tab.editor.SetIndent(gtk_spin_button_get_value_as_int(indent));
        tab.editor.SetUseTabs(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(tabs)));
        tab.editor.ConvertEOLs(mode);
        tab.editor.SetEOLMode(mode);
        updateTitle(tab);
        updatePosition(tab);
        scheduleDraft(tab);
    }
    gtk_widget_destroy(dialog);
}

void refreshAppearance(GtkApplication* app)
{
    for (auto* it = gtk_application_get_windows(app); it; it = it->next)
    {
        auto* frame = GTK_WIDGET(it->data);
        auto* book = notebook(frame);
        if (!book)
            continue;
        for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
        {
            auto* doc = tabAt(book, i);
            setFileLanguage(*doc);
            refreshRegexCapture(doc->widget);
            updateLineNumbers(doc->editor);
            updateZoom(*doc);
        }
        if (auto* tab = currentTab(frame))
            syncViewActions(*tab);
    }
}

void configureShortcuts(GSimpleAction*, GVariant*, gpointer data)
{
    auto* frame = GTK_WINDOW(data);
    auto directory = std::string(g_get_user_config_dir()) + "/revpad";
    g_mkdir_with_parents(directory.c_str(), 0700);
    auto* file = g_file_new_for_path((directory + "/shortcuts.ini").c_str());
    GError* error = nullptr;
    auto* stream = g_file_create(file, G_FILE_CREATE_PRIVATE, nullptr, &error);
    if (stream)
    {
        constexpr std::string_view contents =
            "# Editor shortcuts. Reopen RevPad after saving changes.\n"
            "# Hold the modifiers while pressing each key in a two-key shortcut.\n"
            "[shortcuts]\n# cmdCodeReview=Ctrl|Shift,VK_F8\n# cmdBookmarkToggle=Ctrl,K,B\n";
        g_output_stream_write_all(G_OUTPUT_STREAM(stream), contents.data(), contents.size(), nullptr, nullptr, &error);
        if (!error) g_output_stream_close(G_OUTPUT_STREAM(stream), nullptr, &error);
        g_object_unref(stream);
    }
    else if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_EXISTS))
        g_clear_error(&error);
    if (error)
    {
        auto* dialog = gtk_message_dialog_new(frame, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE,
                                              "%s", error->message);
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        g_clear_error(&error);
    }
    else
        openDocument(gtk_window_get_application(frame), file, nullptr);
    g_object_unref(file);
}

void editAction(GSimpleAction* action, GVariant*, gpointer data)
{
    auto& tab = *currentTab(data);
    std::string_view name = g_action_get_name(G_ACTION(action));
    auto* focus = gtk_window_get_focus(GTK_WINDOW(data));
    if (GTK_IS_EDITABLE(focus))
    {
        auto* entry = GTK_EDITABLE(focus);
        if (name == "select-all") { gtk_editable_select_region(entry, 0, -1); return; }
        if (name == "copy") { gtk_editable_copy_clipboard(entry); return; }
        if (name == "cut") { gtk_editable_cut_clipboard(entry); return; }
        if (name == "paste") { gtk_editable_paste_clipboard(entry); return; }
    }
    auto& prefs = Preferences::get();
    if (name == "toggle-overtype")
    {
        tab.editor.SetOvertype(!tab.editor.Overtype());
        updatePosition(tab);
    }
    else if (name == "cut-formatted" || name == "copy-formatted")
        copyFormatted(tab.widget, tab.editor, name == "cut-formatted");
    else if (name == "delete-selection")
        tab.editor.Clear();
    else if (name == "syntax-language")
    {
        auto languages = availableLanguages(false);
        std::vector<ChoiceRow> rows{{"Automatic", "Use the file name"}, {"Plain Text", ""}};
        int initial = tab.languageOverride ? 1 : 0;
        for (auto language : languages)
        {
            if (tab.languageOverride == language)
                initial = static_cast<int>(rows.size());
            rows.push_back({std::string(language), ""});
        }
        int choice = chooseRow(GTK_WINDOW(tab.frame), "Syntax Language", "Find a language", "_Apply", rows, initial);
        if (choice >= 0)
        {
            if (choice == 0)
                tab.languageOverride.reset();
            else
                tab.languageOverride = choice == 1 ? std::string_view{} : languages[choice - 2];
            if (tab.file) prefs.setSyntaxLanguage(tab.file, tab.languageOverride);
            setFileLanguage(tab);
            updatePosition(tab);
        }
    }
    else if (name == "functions")
    {
        auto from = location(tab);
        showFunctions(GTK_WINDOW(tab.frame), tab.editor, functionDefinition(tab.language));
        trail(tab.frame).record(std::move(from), location(tab));
    }
    else if (name == "sort-lines")
        sortLines(GTK_WINDOW(tab.frame), tab.editor);
    else if (name == "paste-history")
    {
        auto* history = static_cast<ClipboardHistory*>(g_object_get_data(G_OBJECT(tab.frame), "clipboard-history"));
        history->paste(GTK_WINDOW(tab.frame), tab.editor);
    }
    else if (name == "follow-file")
    {
        if (!tab.following)
        {
            if (!tab.file || tab.modified())
                return;
            tab.protectedBeforeFollow = tab.editor.ReadOnly();
            tab.following = true;
            tab.editor.AutoCCancel();
            tab.editor.SetReadOnly(true);
            tab.watch->check();
            tab.editor.GotoPos(tab.editor.Length());
            tab.editor.ScrollCaret();
        }
        else
        {
            tab.following = false;
            tab.editor.SetReadOnly(tab.protectedBeforeFollow);
        }
        updatePosition(tab);
        syncHistory(tab);
    }
    else if (name == "read-only")
    {
        tab.editor.AutoCCancel();
        tab.editor.SetReadOnly(!tab.editor.ReadOnly());
        updatePosition(tab);
        syncHistory(tab);
    }
    else if (name == "document-format" || name == "new-defaults")
        documentFormat(tab, name == "new-defaults");
    else if (name == "auto-save")
        prefs.setFlag("auto-save", !prefs.flag("auto-save", false));
    else if (name == "auto-braces")
        prefs.setFlag("auto-braces", !prefs.flag("auto-braces", true));
    else if (name == "spell-correct")
    {
        auto& editor = tab.editor;
        if (!prefs.flag("spell-check", false)) return;
        auto at = editor.CurrentPos();
        if (!editor.IndicatorValueAt(spellingIndicator, at) && at > 0) --at;
        if (!editor.IndicatorValueAt(spellingIndicator, at)) return;
        auto start = editor.IndicatorStart(spellingIndicator, at), end = editor.IndicatorEnd(spellingIndicator, at);
        auto word = editor.StringOfRange({start, end});
        auto suggestions = editor.ReadOnly() ? std::vector<std::string>{} : spellingSuggestions(word);
        std::vector<ChoiceRow> rows;
        for (const auto& suggestion : suggestions) rows.push_back({suggestion, ""});
        rows.push_back({"Ignore for This Session", ""});
        rows.push_back({"Add to Dictionary", ""});
        int choice = chooseRow(GTK_WINDOW(tab.frame), "Check Spelling", word.c_str(), "_Apply", rows);
        if (choice < 0) return;
        if (static_cast<size_t>(choice) < suggestions.size())
        {
            if (editor.StringOfRange({start, end}) != word || editor.ReadOnly()) return;
            editor.SetTargetRange(start, end);
            editor.ReplaceTarget(suggestions[choice]);
        }
        else if (!acceptSpelling(word, static_cast<size_t>(choice) == suggestions.size() + 1))
        {
            auto* dialog = gtk_message_dialog_new(GTK_WINDOW(tab.frame), GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
                GTK_BUTTONS_CLOSE, "Could not save this word in the personal dictionary.");
            gtk_dialog_run(GTK_DIALOG(dialog));
            gtk_widget_destroy(dialog);
        }
        auto* book = notebook(tab.frame);
        for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
            checkVisibleSpelling(tabAt(book, i)->editor, true, prefs.flag("spell-uppercase", true), prefs.flag("spell-comments", false));
    }
    else if (name == "spell-check" || name == "spell-uppercase" || name == "spell-comments" || name == "spell-language")
    {
        if (name == "spell-language" || (name == "spell-check" && !prefs.flag("spell-check", false)))
        {
            auto languages = spellingLanguages();
            if (languages.empty())
            {
                auto* dialog = gtk_message_dialog_new(GTK_WINDOW(tab.frame), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO,
                    GTK_BUTTONS_CLOSE, "Install a Hunspell dictionary to check spelling.");
                gtk_dialog_run(GTK_DIALOG(dialog));
                gtk_widget_destroy(dialog);
                return;
            }
            if (name == "spell-language")
            {
                std::vector<ChoiceRow> rows;
                int initial = 0;
                for (const auto& language : languages)
                {
                    if (language == spellingLanguage()) initial = rows.size();
                    rows.push_back({language, ""});
                }
                int index = chooseRow(GTK_WINDOW(tab.frame), "Spelling Language", "Find a dictionary", "_Apply", rows, initial);
                if (index < 0 || !setSpellingLanguage(languages[index])) return;
                prefs.setSpellLanguage(languages[index].c_str());
            }
        }
        if (name != "spell-language")
            prefs.setFlag(name.data(), !prefs.flag(name.data(), name == "spell-uppercase"));
        auto* book = notebook(tab.frame);
        for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
        {
            auto* doc = tabAt(book, i);
            checkVisibleSpelling(doc->editor, prefs.flag("spell-check", false), prefs.flag("spell-uppercase", true), prefs.flag("spell-comments", false));
            doc->spellingDirty = true;
        }
    }
    else if (name == "automatic-completion")
    {
        bool enabled = !prefs.flag("automatic-completion", true);
        prefs.setFlag("automatic-completion", enabled);
        if (!enabled)
            tab.editor.AutoCCancel();
    }
    else if (name == "completion")
        tab.completion->suggest(true);
    else if (name == "configure-styles")
    {
        if (configureSyntaxStyles(GTK_WINDOW(tab.frame), tab.language))
            refreshAppearance(gtk_window_get_application(GTK_WINDOW(tab.frame)));
    }
    else if (name == "configure-snippets")
    {
        if (configureSnippets(GTK_WINDOW(tab.frame), tab.language))
        {
            auto* book = notebook(tab.frame);
            for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
                tabAt(book, i)->completion->refreshSnippets();
        }
    }
    else if (name == "snippet")
        tab.completion->insertSnippet(GTK_WINDOW(tab.frame));
    else if (name == "wrap-indent")
    {
        bool enabled = tab.editor.WrapIndentMode() != Scintilla::WrapIndentMode::Indent;
        prefs.setFlag("wrap-indent", enabled);
        applyWrapIndent(tab.editor, enabled);
    }
    else if (name == "right-margin")
    {
        if (chooseRightMargin(GTK_WINDOW(tab.frame)))
        {
            auto* book = notebook(tab.frame);
            for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
                applyRightMargin(tabAt(book, i)->editor);
        }
    }
    else if (name == "show-git-changes")
    {
        bool enabled = !prefs.flag("show-git-changes", true);
        prefs.setFlag("show-git-changes", enabled);
        auto* book = notebook(tab.frame);
        for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
            tabAt(book, i)->git->setVisible(enabled);
    }
    else if (name == "indentation-guides")
    {
        prefs.setFlag("indentation-guides", !prefs.flag("indentation-guides", true));
        auto* book = notebook(tab.frame);
        for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
        {
            auto& editor = tabAt(book, i)->editor;
            applyIndentationGuides(editor);
            highlightBrace(editor);
        }
    }
    else if (name == "font-smoothing")
    {
        prefs.setFlag("font-smoothing", !prefs.flag("font-smoothing", false));
        refreshAppearance(gtk_window_get_application(GTK_WINDOW(tab.frame)));
    }
    else if (name == "folding-on" || name == "folding-off")
    {
        prefs.setFlag("folding-margin", name == "folding-on");
        auto* book = notebook(tab.frame);
        for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
            applyFoldingMargin(tabAt(book, i)->editor);
    }
    else if (name == "line-numbers")
    {
        prefs.setFlag("line-numbers", !prefs.flag("line-numbers", true));
        auto* book = notebook(tab.frame);
        for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
            updateLineNumbers(tabAt(book, i)->editor);
    }
    else if (name == "theme" || name == "system-theme" || name == "font")
    {
        auto* app = gtk_window_get_application(GTK_WINDOW(tab.frame));
        if (name == "font")
        {
            if (!chooseEditorFont(GTK_WINDOW(tab.frame)))
                return;
        }
        else
        {
            bool dark = editorUsesDarkTheme();
            bool system = name == "system-theme" && !prefs.flag("system-theme", false);
            prefs.setFlag("system-theme", system);
            if (!system)
                prefs.setFlag("dark", name == "theme" ? !dark : dark);
            applyThemePreference(app);
        }
        refreshAppearance(app);
    }
    else
        editCommand(tab.editor, name, tab.comment);
    if (name == "wrap") prefs.setFlag("wrap", tab.editor.WrapMode() != Scintilla::Wrap::None);
    if (name == "whitespace") prefs.setFlag("whitespace", tab.editor.ViewWS() != Scintilla::WhiteSpace::Invisible);
    if (name == "eol") prefs.setFlag("eol", tab.editor.ViewEOL());
    syncViewActions(tab);
    if ((name == "bookmark" || name == "clear-bookmarks") && tab.file) prefs.setBookmarks(tab.file, bookmarkLines(tab.editor));
    gtk_widget_grab_focus(tab.widget);
}

void palette(GSimpleAction*, GVariant*, gpointer data)
{
    chooseCommand(GTK_WINDOW(data));
}

void installEditorChords(GtkWidget* frame)
{
    auto* shortcuts = new std::vector<UserShortcut>(loadUserShortcuts());
    g_object_set_data_full(G_OBJECT(frame), "user-shortcuts", shortcuts, +[](gpointer data) {
        delete static_cast<std::vector<UserShortcut>*>(data);
    });
    // Handle the second key before GTK dispatches single-key accelerators such as Ctrl+W.
    g_signal_connect(frame, "key-press-event", G_CALLBACK(+[](GtkWidget* frame, GdkEventKey* key, gpointer) -> gboolean {
        auto* tab = currentTab(frame);
        if (!tab || gtk_window_get_focus(GTK_WINDOW(frame)) != tab->widget)
            return FALSE;
        auto prefix = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(frame), "shortcut-prefix"));
        if (key->is_modifier)
            return FALSE;
        g_object_set_data(G_OBJECT(frame), "shortcut-prefix", nullptr);
        auto modifiers = key->state & gtk_accelerator_get_default_mod_mask();
        auto symbol = gdk_keyval_to_lower(key->keyval);
        auto* group = G_ACTION_GROUP(frame);
        const auto& bindings = *static_cast<const std::vector<UserShortcut>*>(g_object_get_data(G_OBJECT(frame), "user-shortcuts"));
        for (auto it = bindings.rbegin(); it != bindings.rend(); ++it)
        {
            if (modifiers != it->modifiers || (!it->editorMessage && it->action != "nothing" && (!g_action_group_has_action(group, it->action.c_str()) ||
                g_action_group_get_action_parameter_type(group, it->action.c_str()))))
                continue;
            if (prefix ? (prefix != it->first || symbol != it->second) : symbol != it->first)
                continue;
            if (tab->git && (it->editorMessage || it->action == "nothing")) tab->git->dismissDeletion();
            if (!prefix && it->second)
                g_object_set_data(G_OBJECT(frame), "shortcut-prefix", GUINT_TO_POINTER(symbol));
            else if (it->editorMessage)
                tab->editor.Call(static_cast<Scintilla::Message>(it->editorMessage));
            else if (it->action != "nothing")
                g_action_group_activate_action(group, it->action.c_str(), nullptr);
            return TRUE;
        }
        if (modifiers != GDK_CONTROL_MASK)
            return FALSE;
        if (prefix)
        {
            const char* command = nullptr;
            if (prefix == GDK_KEY_e && key->keyval == GDK_KEY_w) command = "wrap";
            if (prefix == GDK_KEY_k && key->keyval == GDK_KEY_k) command = "bookmark";
            if (prefix == GDK_KEY_k && key->keyval == GDK_KEY_o) command = "corresponding";
            if (command)
            {
                g_action_group_activate_action(G_ACTION_GROUP(frame), command, nullptr);
                return TRUE;
            }
        }
        if (key->keyval == GDK_KEY_e || key->keyval == GDK_KEY_k)
        {
            g_object_set_data(G_OBJECT(frame), "shortcut-prefix", GUINT_TO_POINTER(key->keyval));
            return TRUE;
        }
        return FALSE;
    }), nullptr);
    g_signal_connect(frame, "key-release-event", G_CALLBACK(+[](GtkWidget* frame, GdkEventKey* key, gpointer) -> gboolean {
        if (key->is_modifier || key->keyval == GDK_KEY_Control_L || key->keyval == GDK_KEY_Control_R)
            g_object_set_data(G_OBJECT(frame), "shortcut-prefix", nullptr);
        return FALSE;
    }), nullptr);
    g_signal_connect(frame, "set-focus", G_CALLBACK(+[](GtkWindow* frame, GtkWidget*, gpointer) {
        g_object_set_data(G_OBJECT(frame), "shortcut-prefix", nullptr);
    }), nullptr);
    g_signal_connect(frame, "focus-out-event", G_CALLBACK(+[](GtkWidget* frame, GdkEventFocus*, gpointer) -> gboolean {
        g_object_set_data(G_OBJECT(frame), "shortcut-prefix", nullptr);
        return FALSE;
    }), nullptr);
}

void dismissDeletionForAction(GSimpleAction*, GVariant*, gpointer frame)
{
    if (auto* tab = currentTab(frame); tab && tab->git)
        tab->git->dismissDeletion();
}

GtkWidget* createWindow(GtkApplication* app)
{
    auto* frame = gtk_application_window_new(app);
    g_object_set_data_full(G_OBJECT(frame), "mark-patterns", new MarkPatterns,
        [](gpointer data) { delete static_cast<MarkPatterns*>(data); });
    auto* clipboard = gtk_widget_get_clipboard(frame, GDK_SELECTION_CLIPBOARD);
    g_object_set_data_full(G_OBJECT(frame), "clipboard-history", new ClipboardHistory(clipboard),
        [](gpointer data) { delete static_cast<ClipboardHistory*>(data); });
    g_object_set_data_full(G_OBJECT(frame), "closed-tabs", new ClosedTabs,
        [](gpointer data) { delete static_cast<ClosedTabs*>(data); });
    g_object_set_data_full(G_OBJECT(frame), "navigation", new NavigationTrail,
        [](gpointer data) { delete static_cast<NavigationTrail*>(data); });
    g_object_set_data_full(G_OBJECT(frame), "clang-client", new ClangLookup,
        [](gpointer data) { delete static_cast<ClangLookup*>(data); });
    const GActionEntry entries[] = {{"quit", +[](GSimpleAction*, GVariant*, gpointer window) { gtk_window_close(GTK_WINDOW(window)); }}, {"page-setup", printTab}, {"print-now", printTab}, {"print", printTab}, {"reload", reload}, {"reload-as", reload}, {"save-all", saveAll}, {"restore-session", sessionCommand}, {"save-session-drafts", sessionCommand, nullptr, "true"}, {"restore-on-start", sessionCommand, nullptr, "false"}, {"reopen", reopen}, {"recent-files", recent}, {"recent-folders", recent},{"palette", palette},
        {"configuration", +[](GSimpleAction*, GVariant*, gpointer frame) { showConfiguration(GTK_WINDOW(frame)); }},
        {"run", +[](GSimpleAction*, GVariant*, gpointer data) {
            auto* model = g_menu_new();
            populateLaunchMenu(model);
            auto* menu = gtk_menu_new_from_model(G_MENU_MODEL(model));
            g_object_unref(model);
            gtk_menu_attach_to_widget(GTK_MENU(menu), GTK_WIDGET(data), nullptr);
            g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), nullptr);
            gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(data), GDK_GRAVITY_CENTER, GDK_GRAVITY_CENTER, nullptr);
        }}, {"launch-manager", launchAction}, {"launch-terminal", launchAction}, {"configure-launch", launchAction},
        {"launch-0", launchAction}, {"launch-1", launchAction}, {"launch-2", launchAction}, {"launch-3", launchAction}, {"launch-4", launchAction}, {"launch-5", launchAction}, {"launch-6", launchAction}, {"launch-7", launchAction}, {"launch-8", launchAction}, {"launch-9", launchAction},
        {"open-path", openPathAtCaret}, {"copy-path", fileAction}, {"copy-dir", fileAction}, {"copy-name", fileAction}, {"file-properties", fileAction}, {"delete-file", deleteFile},
        {"mark-1", markSelection}, {"mark-2", markSelection}, {"mark-3", markSelection}, {"mark-4", markSelection}, {"clear-marks", markSelection},
        {"delete-selection", editAction}, {"cut-formatted", editAction}, {"copy-formatted", editAction}, {"cut", editAction}, {"copy", editAction}, {"paste", editAction}, {"paste-history", editAction}, {"select-all", editAction},
        {"duplicate", editAction}, {"line-ends", editAction}, {"remove-empty", editAction}, {"move-up", editAction}, {"move-down", editAction},
        {"uppercase", editAction}, {"lowercase", editAction}, {"comment", editAction}, {"uncomment", editAction}, {"block-comment", editAction}, {"toggle-comment", editAction},
        {"join-lines", editAction}, {"split-lines", editAction}, {"sort-lines", editAction}, {"trim", editAction}, {"tabs-to-spaces", editAction}, {"spaces-to-tabs", editAction},
        {"folding-on", editAction}, {"folding-off", editAction}, {"fold-all", editAction}, {"fold-current", editAction}, {"fold-collapse", editAction}, {"fold-expand", editAction},
        {"fold-level-0", editAction},
        {"fold-level-1", editAction},
        {"fold-level-2", editAction},
        {"fold-level-3", editAction},
        {"fold-level-4", editAction},
        {"fold-level-5", editAction},
        {"fold-level-6", editAction},
        {"fold-level-7", editAction},
        {"fold-level-8", editAction},
        {"fold-level-9", editAction},
        {"bookmark", editAction}, {"clear-bookmarks", editAction}, {"previous-bookmark", editAction}, {"next-bookmark", editAction},
        {"toggle-overtype", editAction}, {"select-zoom", selectZoom, "i"}, {"zoom-in", editAction}, {"zoom-out", editAction}, {"zoom-reset", editAction},
        {"follow-file", editAction, nullptr, "false"}, {"read-only", editAction, nullptr, "false"}, {"configure-shortcuts", configureShortcuts}, {"syntax-language", editAction}, {"functions", editAction}, {"document-format", editAction}, {"new-defaults", editAction}, {"auto-save", editAction, nullptr, "false"}, {"spell-check", editAction, nullptr, "false"}, {"spell-language", editAction}, {"spell-correct", editAction}, {"spell-comments", editAction, nullptr, "false"}, {"spell-uppercase", editAction, nullptr, "true"}, {"auto-braces", editAction, nullptr, "true"}, {"automatic-completion", editAction, nullptr, "true"}, {"completion", editAction}, {"snippet", editAction}, {"configure-snippets", editAction}, {"configure-styles", editAction}, {"multi-edit", editAction}, {"font", editAction}, {"font-smoothing", editAction, nullptr, "false"}, {"right-margin", editAction}, {"indentation-guides", editAction, nullptr, "true"}, {"line-numbers", editAction, nullptr, "true"}, {"theme", editAction, nullptr, "true"}, {"system-theme", editAction, nullptr, "false"}, {"wrap-indent", editAction, nullptr, "false"}, {"wrap", editAction, nullptr, "false"}, {"whitespace", editAction, nullptr, "false"}, {"eol", editAction, nullptr, "false"}, {"brace", editAction}, {"select-braces", editAction},
        {"peek", lookupSymbol}, {"back", historyJump}, {"forward", historyJump}, {"dependencies", dependencies}, {"review", codeReview}, {"build-project", codeReview}, {"corresponding", lookupSymbol}, {"definition", lookupSymbol}, {"references", lookupSymbol}, {"find-folder", searchFolder}, {"find-file", searchFolder}, {"reveal-file", workspaceAction}, {"workspace", workspaceAction}, {"open-folder", workspaceAction}, {"select-tab", tabCommand, "i"}, {"tab-list", tabCommand}, {"close-all", tabCommand}, {"close-others", tabCommand}, {"close", tabCommand}, {"next-tab", tabCommand}, {"previous-tab", tabCommand},
                                    {"show-git-changes", editAction, nullptr, "true"}, {"next-change", navigateChange}, {"previous-change", navigateChange}, {"next-changed-file", navigateChangedFile}, {"previous-changed-file", navigateChangedFile}, {"new", newDocument}, {"new-copy", newDocument}, {"goto", goToLine}, {"open", chooseFile}, {"save", save}, {"save-as", save}, {"undo", history}, {"redo", history},
                                    {"regex-capture", findAction}, {"replace", findAction}, {"replace-one", findAction}, {"replace-all", findAction}, {"find", findAction}, {"find-selected-next", findAction}, {"find-selected-previous", findAction}, {"find-next", findAction}, {"find-previous", findAction}};
    for (auto entry : entries)
    {
        auto run = entry.activate;
        entry.activate = nullptr;
        g_action_map_add_action_entries(G_ACTION_MAP(frame), &entry, 1, frame);
        auto* action = g_action_map_lookup_action(G_ACTION_MAP(frame), entry.name);
        if (run != navigateChange)
            g_signal_connect(action, "activate", G_CALLBACK(dismissDeletionForAction), frame);
        g_signal_connect(action, "activate", G_CALLBACK(run), frame);
    }
    syncReopen(frame);
    syncLaunchActions(frame);
    auto* drafts = g_action_map_lookup_action(G_ACTION_MAP(frame), "save-session-drafts");
    g_simple_action_set_state(G_SIMPLE_ACTION(drafts), g_variant_new_boolean(Preferences::get().flag("save-session-drafts", true)));
    auto* restore = g_action_map_lookup_action(G_ACTION_MAP(frame), "restore-on-start");
    g_simple_action_set_state(G_SIMPLE_ACTION(restore), g_variant_new_boolean(Preferences::get().flag("restore-on-start", false)));
    g_signal_connect(frame, "delete-event", G_CALLBACK(closeWindow), nullptr);

    auto* layout = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_pack_start(GTK_BOX(layout), createRibbon(GTK_WINDOW(frame)), FALSE, FALSE, 0);
    auto* ribbonAction = g_action_map_lookup_action(G_ACTION_MAP(frame), "toggle-ribbon");
    g_signal_connect(ribbonAction, "activate", G_CALLBACK(dismissDeletionForAction), frame);
    auto* book = gtk_notebook_new();
    g_signal_connect_after(book, "page-removed", G_CALLBACK(+[](GtkNotebook*, GtkWidget*, guint, gpointer data) {
        updateSaveAll(GTK_WIDGET(data));
    }), frame);
    installEditorChords(frame);
    installTabSwitcher(GTK_WINDOW(frame), GTK_NOTEBOOK(book));
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(book), TRUE);
    g_object_set_data(G_OBJECT(frame), "documents", book);
    auto* panes = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_wide_handle(GTK_PANED(panes), TRUE);
    gtk_widget_set_name(panes, "workspace-split");
    g_signal_connect_after(panes, "realize", G_CALLBACK(+[](GtkWidget* widget, gpointer) {
        auto* handle = gtk_paned_get_handle_window(GTK_PANED(widget));
        auto* display = gtk_widget_get_display(widget);
        auto* cursor = gdk_cursor_new_for_display(display, GDK_SB_H_DOUBLE_ARROW);
        gdk_window_set_cursor(handle, cursor);
        g_clear_object(&cursor);
    }), nullptr);
    auto* workspace = createWorkspace(app, showWindow);
    g_object_set_data(G_OBJECT(frame), "workspace-pane", workspace);
    auto gitPoll = g_timeout_add_seconds(5, +[](gpointer data) -> gboolean {
        auto* frame = GTK_WIDGET(data);
        pollWorkspaceStatus(workspacePane(frame));
        auto* tab = currentTab(frame);
        if (tab && tab->git && gtk_widget_get_mapped(tab->widget))
            tab->git->pollBaseline();
        return G_SOURCE_CONTINUE;
    }, frame);
    g_signal_connect(frame, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer timer) {
        g_source_remove(GPOINTER_TO_UINT(timer));
    }), GUINT_TO_POINTER(gitPoll));
    gtk_paned_pack1(GTK_PANED(panes), workspace, FALSE, TRUE);
    gtk_paned_pack2(GTK_PANED(panes), book, TRUE, TRUE);
    auto& prefs = Preferences::get();
    gtk_paned_set_position(GTK_PANED(panes), std::max(0, prefs.number("workspace-width", 240)));
    gtk_box_pack_start(GTK_BOX(layout), panes, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(frame), layout);
    auto* display = gtk_widget_get_display(frame);
    auto* monitor = gdk_display_get_primary_monitor(display);
    if (!monitor)
        monitor = gdk_display_get_monitor(display, 0);
    GdkRectangle area{0, 0, 1024, 680};
    if (monitor)
        gdk_monitor_get_workarea(monitor, &area);
    auto* normal = new GdkRectangle{0, 0, std::clamp(prefs.number("window-width", 1024), 1, std::max(1, area.width)),
        std::clamp(prefs.number("window-height", 680), 1, std::max(1, area.height))};
    g_object_set_data_full(G_OBJECT(frame), "normal-size", normal, [](gpointer data) { delete static_cast<GdkRectangle*>(data); });
    gtk_window_set_default_size(GTK_WINDOW(frame), normal->width, normal->height);
    g_signal_connect(frame, "configure-event", G_CALLBACK(+[](GtkWidget* frame, GdkEventConfigure*, gpointer data) -> gboolean {
        auto state = gdk_window_get_state(gtk_widget_get_window(frame));
        if (!(state & (GDK_WINDOW_STATE_MAXIMIZED | GDK_WINDOW_STATE_FULLSCREEN | GDK_WINDOW_STATE_ICONIFIED)))
        {
            // The event size includes client-side decorations on Wayland. Save the size
            // gtk_window_set_default_size expects so the window does not grow each launch.
            auto* normal = static_cast<GdkRectangle*>(data);
            gtk_window_get_size(GTK_WINDOW(frame), &normal->width, &normal->height);
        }
        return FALSE;
    }), normal);
    if (prefs.flag("maximized", false))
        gtk_window_maximize(GTK_WINDOW(frame));
    g_signal_connect(frame, "focus-in-event", G_CALLBACK(+[](GtkWidget* frame, GdkEventFocus*, gpointer) -> gboolean {
        refreshWorkspaceStatus(workspacePane(frame));
        return FALSE;
    }), nullptr);
    gtk_drag_dest_set(frame, GTK_DEST_DEFAULT_ALL, nullptr, 0, GDK_ACTION_COPY);
    gtk_drag_dest_add_uri_targets(frame);
    g_signal_connect(frame, "drag-data-received", G_CALLBACK(+[](GtkWidget* frame, GdkDragContext* context,
        gint, gint, GtkSelectionData* selection, guint, guint time, gpointer) {
        auto** uris = gtk_selection_data_get_uris(selection);
        bool opened = uris && uris[0];
        openUris(frame, uris);
        g_strfreev(uris);
        gtk_drag_finish(context, opened, FALSE, time);
    }), nullptr);
    g_signal_connect(book, "switch-page", G_CALLBACK(+[](GtkNotebook* book, GtkWidget* page, guint, gpointer data) {
        auto* from = tabAt(book, gtk_notebook_get_current_page(book));
        auto* to = static_cast<EditorTab*>(g_object_get_data(G_OBJECT(page), "document"));
        if (from && from != to) autoSave(*from);
        if (from && to)
            trail(GTK_WIDGET(data)).record(location(*from), location(*to));
    }), frame);
    g_signal_connect_after(book, "switch-page", G_CALLBACK(+[](GtkNotebook*, GtkWidget* page, guint, gpointer) {
        auto* tab = static_cast<EditorTab*>(g_object_get_data(G_OBJECT(page), "document"));
        syncHistory(*tab);
        syncViewActions(*tab);
        updateTitle(*tab);
        gtk_widget_grab_focus(tab->widget);
    }), nullptr);
    gtk_widget_show_all(frame);
    gtk_widget_hide(workspace);
    return frame;
}

bool askCreateFile(GtkApplication* app, GFile* file)
{
    GError* error = nullptr;
    auto* name = g_file_get_parse_name(file);
    auto* parent = gtk_application_get_active_window(app);
    auto* dialog = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                                          "Create %s?", name);
    g_free(name);
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "_Cancel", GTK_RESPONSE_CANCEL, "_Create", GTK_RESPONSE_ACCEPT, nullptr);
    auto response = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    if (response != GTK_RESPONSE_ACCEPT) return false;
    auto* stream = g_file_create(file, G_FILE_CREATE_NONE, nullptr, &error);
    if (stream)
    {
        g_output_stream_close(G_OUTPUT_STREAM(stream), nullptr, &error);
        g_object_unref(stream);
    }
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_EXISTS)) g_clear_error(&error);
    if (!error) return true;
    dialog = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", error->message);
    g_error_free(error);
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    return false;
}

void openDocument(GtkApplication* app, GFile* file, const Draft* draft, MissingFile missing)
{
    auto* active = gtk_application_get_active_window(app);
    if (!draft && file && g_file_query_file_type(file, G_FILE_QUERY_INFO_NONE, nullptr) == G_FILE_TYPE_DIRECTORY)
    {
        if (!active)
        {
            showWindow(app, nullptr);
            active = gtk_application_get_active_window(app);
        }
        setWorkspaceFolder(workspacePane(GTK_WIDGET(active)), file);
        gtk_window_present(active);
        return;
    }
    bool alreadyOpen = false;
    if (active && file)
    {
        auto* book = notebook(GTK_WIDGET(active));
        for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
        {
            auto* tab = tabAt(book, i);
            if (tab->file && g_file_equal(file, tab->file))
            {
                if (draft)
                {
                    alreadyOpen = true;
                    break;
                }
                gtk_notebook_set_current_page(book, i);
                gtk_window_present(active);
                return;
            }
        }
    }
    GError* error = nullptr;
    gchar* etag = nullptr;
    std::string text;
    Encoding encoding = file || draft ? Encoding::Utf8 : defaultEncoding();
    std::string digest;
    if (file)
        loadText(file, text, encoding, &etag, &error, &digest);
    bool pendingDraft = draft && !alreadyOpen && draft->etag == pendingDocumentTag;
    bool newTab = (missing == MissingFile::NewTab || pendingDraft) && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    if (newTab)
    {
        g_clear_error(&error);
        encoding = draft ? draft->encoding : defaultEncoding();
    }
    if (missing == MissingFile::Ask && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
    {
        g_clear_error(&error);
        if (!askCreateFile(app, file)) return;
        loadText(file, text, encoding, &etag, &error, &digest);
    }
    bool detached = false;
    if (draft && file && !newTab)
    {
        auto separator = draft->etag.find('\n');
        detached = alreadyOpen || error || !etag || draft->etag.substr(0, separator) != etag ||
                   (separator != std::string::npos && draft->etag.substr(separator + 1) != digest);
    }
    if (detached)
    {
        g_clear_error(&error);
        g_clear_pointer(&etag, g_free);
        text.clear();
    }
    if (error)
    {
        auto* dialog = gtk_message_dialog_new(gtk_application_get_active_window(app), GTK_DIALOG_MODAL,
            GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", error->message);
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        g_error_free(error);
        g_free(etag);
        return;
    }

    auto* window = new EditorTab{active ? GTK_WIDGET(active) : createWindow(app), scintilla_object_new(), {},
                              file && !detached ? G_FILE(g_object_ref(file)) : nullptr, etag, draft ? draft->encoding : encoding};
    window->unsavedCopy = window->needsSaveAs = newTab;
    window->savedEncoding = encoding;
    window->encodingExplicit = draft != nullptr;
    if (draft)
    {
        window->draftPath = draft->path;
        window->recoveredName = draft->name;
        if (detached)
        {
            auto* name = g_file_get_parse_name(file);
            window->recoveredName = std::string("Recovered — ") + name;
            g_free(name);
        }
    }
    if (!window->file && window->recoveredName.empty())
    {
        auto* book = notebook(window->frame);
        auto number = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(book), "untitled-count"));
        bool used;
        do
        {
            window->recoveredName = "Untitled " + std::to_string(++number);
            used = false;
            for (int i = 0; i < gtk_notebook_get_n_pages(book); ++i)
                if (!tabAt(book, i)->closing && tabAt(book, i)->recoveredName == window->recoveredName)
                    used = true;
        } while (used);
        g_object_set_data(G_OBJECT(book), "untitled-count", GUINT_TO_POINTER(number));
    }
    auto* layout = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    window->page = layout;
    g_object_set_data_full(G_OBJECT(layout), "document", window,
        [](gpointer data) { delete static_cast<EditorTab*>(data); });
    auto* sci = SCINTILLA_OBJECT(window->widget);
    window->editor.SetFnPtr(reinterpret_cast<Scintilla::FunctionDirect>(
        scintilla_object_send_message(sci, SCI_GETDIRECTSTATUSFUNCTION, 0, 0)),
        scintilla_object_send_message(sci, SCI_GETDIRECTPOINTER, 0, 0));
    g_signal_connect(window->widget, "event", G_CALLBACK(+[](GtkWidget*, GdkEvent* event, gpointer data) -> gboolean {
        auto& tab = *static_cast<EditorTab*>(data);
        if (tab.git && (event->type == GDK_BUTTON_PRESS || event->type == GDK_SCROLL ||
                        (event->type == GDK_KEY_PRESS && !event->key.is_modifier && event->key.keyval != GDK_KEY_F9 && event->key.keyval != GDK_KEY_F10)))
            tab.git->dismissDeletion();
        return FALSE;
    }), window);
    installEditorMenu(window->widget, window->editor);
    window->completion = std::make_unique<Completion>(window->editor);
    g_signal_connect(window->widget, "key-press-event", G_CALLBACK(+[](GtkWidget*, GdkEventKey* key, gpointer data) -> gboolean {
        auto& tab = *static_cast<EditorTab*>(data);
#ifdef __APPLE__
        constexpr auto primary = GDK_META_MASK;
#else
        constexpr auto primary = GDK_CONTROL_MASK;
#endif
        if ((key->state & gtk_accelerator_get_default_mod_mask()) == primary)
        {
            if (key->keyval == GDK_KEY_c || key->keyval == GDK_KEY_Insert)
            {
                tab.editor.CopyAllowLine();
                return TRUE;
            }
            if (key->keyval == GDK_KEY_x)
            {
                if (!tab.editor.ReadOnly())
                    tab.editor.CutAllowLine();
                return TRUE;
            }
        }
        if (!(key->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_SUPER_MASK | primary)) &&
            (key->keyval == '(' || key->keyval == '[' || key->keyval == '{') &&
            Preferences::get().flag("auto-braces", true) && InsertAutoBrace(tab.editor, static_cast<char>(key->keyval)))
            return TRUE;
        return tab.completion->key(key->keyval, static_cast<GdkModifierType>(key->state));
    }), window);
    window->editor.SetCodePage(SC_CP_UTF8);
    window->editor.SetEOLMode((file && !newTab) || draft ? detectEndOfLine(draft ? draft->text : text) : defaultEol());
    applyIndentSettings(window->editor, fileRules(window->file));
    if (!text.empty())
    {
        window->editor.AddText(text.size(), text.data());
        window->editor.GotoPos(0);
    }
    loadSyntaxOverride(*window);
    window->editor.SetMarginTypeN(0, Scintilla::MarginType::Number);
    updateLineNumbers(window->editor);
    window->editor.EmptyUndoBuffer();
    window->editor.SetSavePoint();
    if (draft)
    {
        if (text != draft->text)
        {
            window->editor.SetTargetRange(0, window->editor.Length());
            window->editor.ReplaceTarget(draft->text);
        }
        window->editor.GotoPos(std::clamp<gint64>(draft->caret, 0, window->editor.Length()));
    }
    setFileLanguage(*window);
    window->git = std::make_unique<GitChanges>(window->editor);
    window->git->setVisible(Preferences::get().flag("show-git-changes", true));
    window->git->setFile(window->file);
    configureEditing(window->editor);
    window->marks.configure(window->editor);
    auto& prefs = Preferences::get();
    window->editor.SetZoom(std::clamp(prefs.number("zoom", 0), -1024, 1024));
    applyWrapIndent(window->editor, prefs.flag("wrap-indent", false));
    window->editor.SetWrapMode(prefs.flag("wrap", false) ? Scintilla::Wrap::Word : Scintilla::Wrap::None);
    window->editor.SetViewWS(prefs.flag("whitespace", false) ? Scintilla::WhiteSpace::VisibleAlways : Scintilla::WhiteSpace::Invisible);
    window->editor.SetViewEOL(prefs.flag("eol", false));
    if (window->file)
    {
        prefs.remember("files", window->file);
        restoreBookmarks(window->editor, prefs.bookmarks(window->file));
    }
    g_signal_connect(layout, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer data) {
        auto& tab = *static_cast<EditorTab*>(data);
        tab.waiters.clear();
        tab.git.reset();
        tab.watch.reset();
        if (tab.draftTimer)
        {
            g_source_remove(tab.draftTimer);
            tab.draftTimer = 0;
        }
    }), window);

    window->watch = std::make_unique<FileWatch>([window] {
        return window->following && !window->modified() && reloadBuffer(*window, window->reloadEncoding, true);
    });
    window->digest = std::move(digest);
    window->watch->reset(window->file, window->etag, window->digest);
    gtk_box_pack_start(GTK_BOX(layout), window->watch->widget(), FALSE, FALSE, 0);
    window->findBar = std::make_unique<FindBar>(window->editor, window->widget);
    gtk_box_pack_start(GTK_BOX(layout), window->findBar->widget(), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(layout), window->widget, TRUE, TRUE, 0);
    window->positionLabel = gtk_label_new("");
    gtk_widget_set_name(window->positionLabel, "document-status");
    gtk_label_set_ellipsize(GTK_LABEL(window->positionLabel), PANGO_ELLIPSIZE_END);
    gtk_widget_set_halign(window->positionLabel, GTK_ALIGN_END);
    gtk_widget_set_margin_end(window->positionLabel, 8);
    auto* status = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    auto addStatusButton = [&](const char* action, const char* tooltip, bool expand = false) {
        auto* button = gtk_button_new();
        gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
        gtk_actionable_set_action_name(GTK_ACTIONABLE(button), action);
        gtk_widget_set_tooltip_text(button, tooltip);
        gtk_box_pack_start(GTK_BOX(status), button, expand, expand, 0);
        return button;
    };
    auto* positionButton = addStatusButton("win.goto", "Go to line", true);
    gtk_container_add(GTK_CONTAINER(positionButton), window->positionLabel);
    window->modeButton = addStatusButton("win.toggle-overtype", "Toggle insert or overwrite mode");
    window->formatButton = addStatusButton("win.document-format", "Change encoding, line endings, or indentation");
    window->languageButton = addStatusButton("win.syntax-language", "Choose syntax language");
    window->zoomButton = gtk_menu_button_new();
    gtk_widget_set_name(window->zoomButton, "document-zoom");
    gtk_widget_set_tooltip_text(window->zoomButton, "Choose zoom level");
    gtk_button_set_relief(GTK_BUTTON(window->zoomButton), GTK_RELIEF_NONE);
    auto* zoomMenu = g_menu_new();
    for (int percent = 25; percent <= 200; percent += 25)
    {
        auto label = std::to_string(percent) + "%";
        auto* item = g_menu_item_new(label.c_str(), nullptr);
        g_menu_item_set_action_and_target(item, "win.select-zoom", "i", percent);
        g_menu_append_item(zoomMenu, item);
        g_object_unref(item);
    }
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(window->zoomButton), G_MENU_MODEL(zoomMenu));
    g_object_unref(zoomMenu);
    gtk_box_pack_start(GTK_BOX(status), window->zoomButton, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(layout), status, FALSE, FALSE, 2);
    updateZoom(*window);
    updatePosition(*window);
    g_signal_connect(sci, SCINTILLA_NOTIFY, G_CALLBACK(notify), window);
    auto* labelBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    window->tabLabel = gtk_label_new("");
    g_object_set_data(G_OBJECT(layout), "tab-title", window->tabLabel);
    gtk_container_add(GTK_CONTAINER(labelBox), window->tabLabel);
    auto* closeTabButton = gtk_button_new_from_icon_name("window-close-symbolic", GTK_ICON_SIZE_MENU);
    gtk_button_set_relief(GTK_BUTTON(closeTabButton), GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(closeTabButton, "Close tab");
    g_signal_connect(closeTabButton, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) {
        closeTab(*static_cast<EditorTab*>(data));
    }), window);
    gtk_container_add(GTK_CONTAINER(labelBox), closeTabButton);
    gtk_widget_show_all(labelBox);
    gtk_widget_show_all(layout);
    auto* book = notebook(window->frame);
    auto* tabEvents = gtk_event_box_new();
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(tabEvents), FALSE);
    gtk_container_add(GTK_CONTAINER(tabEvents), labelBox);
    gtk_widget_show(tabEvents);
    g_signal_connect(tabEvents, "button-press-event", G_CALLBACK(+[](GtkWidget*, GdkEventButton* event, gpointer data) -> gboolean {
        auto& tab = *static_cast<EditorTab*>(data);
        if (event->button == GDK_BUTTON_MIDDLE)
        {
            closeTab(tab);
            return TRUE;
        }
        if (!gdk_event_triggers_context_menu(reinterpret_cast<GdkEvent*>(event)))
            return FALSE;
        auto* book = notebook(tab.frame);
        gtk_notebook_set_current_page(book, gtk_notebook_page_num(book, tab.page));
        auto* model = g_menu_new();
        g_menu_append(model, "New Copy", "win.new-copy");
        g_menu_append(model, "Show in File Tree", "win.reveal-file");
        g_menu_append(model, "Copy Path", "win.copy-path");
        g_menu_append(model, "Copy Name", "win.copy-name");
        g_menu_append(model, "Copy Directory", "win.copy-dir");
        g_menu_append(model, "File Properties", "win.file-properties");
        g_menu_append(model, "Move File to Trash", "win.delete-file");
        g_menu_append(model, "Close Tab", "win.close");
        g_menu_append(model, "Close Other Tabs", "win.close-others");
        g_menu_append(model, "Close All Tabs", "win.close-all");
        g_menu_append(model, "Reopen Closed Tab", "win.reopen");
        auto* menu = gtk_menu_new_from_model(G_MENU_MODEL(model));
        g_object_unref(model);
        gtk_menu_attach_to_widget(GTK_MENU(menu), tab.frame, nullptr);
        g_signal_connect_swapped(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), menu);
        gtk_menu_popup_at_pointer(GTK_MENU(menu), reinterpret_cast<GdkEvent*>(event));
        return TRUE;
    }), window);
    auto index = gtk_notebook_append_page(book, layout, tabEvents);
    gtk_notebook_set_tab_reorderable(book, layout, TRUE);
    gtk_notebook_set_current_page(book, index);
    updateTitle(*window);
    syncHistory(*window);
    gtk_widget_hide(window->findBar->widget());
    gtk_widget_grab_focus(window->widget);
}

void showWindow(GtkApplication* app, GFile* file)
{
    openDocument(app, file, nullptr);
}

void restoreDrafts(GtkApplication* app)
{
    auto drafts = readDrafts();
    if (drafts.empty()) return;
    auto session = Preferences::get().session();
    for (const auto& draft : drafts)
    {
        auto* file = draft.uri.empty() ? nullptr : g_file_new_for_uri(draft.uri.c_str());
        openDocument(app, file, &draft);
        auto* frame = gtk_application_get_active_window(app);
        auto* tab = frame ? currentTab(frame) : nullptr;
        if (tab && tab->draftPath == draft.path)
        {
            for (const auto& entry : session.files)
                if (entry.draftPath == draft.path)
                {
                    if (restoreSessionUndo(tab->editor, entry.undoHistory))
                    {
                        if (file && !tab->file) tab->unsavedCopy = true;
                        syncHistory(*tab);
                        updateTitle(*tab);
                    }
                    break;
                }
        }
        g_clear_object(&file);
    }
}

#ifdef __APPLE__
void installMacMenu(GtkApplication* app)
{
    const GActionEntry entries[] = {
        {"about", +[](GSimpleAction*, GVariant*, gpointer data) {
            gtk_show_about_dialog(gtk_application_get_active_window(GTK_APPLICATION(data)),
                "program-name", "RevPad", "version", REVPAD_VERSION, nullptr);
        }},
        {"quit", +[](GSimpleAction*, GVariant*, gpointer data) {
            if (auto* window = gtk_application_get_active_window(GTK_APPLICATION(data)))
                gtk_window_close(window);
        }},
    };
    g_action_map_add_action_entries(G_ACTION_MAP(app), entries, G_N_ELEMENTS(entries), app);

    auto* menu = g_menu_new();
    auto* file = g_menu_new();
    g_menu_append(file, "New", "win.new");
    g_menu_append(file, "Open…", "win.open");
    g_menu_append(file, "Close Tab", "win.close");
    g_menu_append(file, "Save", "win.save");
    g_menu_append(file, "Save As…", "win.save-as");
    g_menu_append(file, "Print…", "win.print");
    g_menu_append_submenu(menu, "File", G_MENU_MODEL(file));
    g_object_unref(file);

    auto* edit = g_menu_new();
    g_menu_append(edit, "Undo", "win.undo");
    g_menu_append(edit, "Redo", "win.redo");
    g_menu_append(edit, "Cut", "win.cut");
    g_menu_append(edit, "Copy", "win.copy");
    g_menu_append(edit, "Paste", "win.paste");
    g_menu_append(edit, "Select All", "win.select-all");
    g_menu_append(edit, "Find…", "win.find");
    g_menu_append(edit, "Replace…", "win.replace");
    g_menu_append_submenu(menu, "Edit", G_MENU_MODEL(edit));
    g_object_unref(edit);
    gtk_application_set_menubar(app, G_MENU_MODEL(menu));
    g_object_unref(menu);
}
#endif

void onStartup(GtkApplication* app, gpointer)
{
    monitorTheme(app, refreshAppearance);

    g_set_application_name("RevPad");
    auto* stream = g_memory_input_stream_new_from_data(iconPng, sizeof(iconPng), nullptr);
    auto* icon = gdk_pixbuf_new_from_stream(stream, nullptr, nullptr);
    g_object_unref(stream);
    if (icon)
    {
        gtk_window_set_default_icon(icon);
        g_object_unref(icon);
    }
    auto spelling = Preferences::get().spellLanguage();
    if (!spelling.empty()) setSpellingLanguage(spelling);
    registerShortcuts(app);
#ifdef __APPLE__
    installMacMenu(app);
#endif
}

void restoreAtStartup(GtkApplication* app)
{
    if (g_object_get_data(G_OBJECT(app), "startup-restored")) return;
    g_object_set_data(G_OBJECT(app), "startup-restored", GINT_TO_POINTER(1));
    restoreDrafts(app);
    if (Preferences::get().flag("restore-on-start", false))
        loadSession(app, false);
}

void restoreStartupFolder(GtkApplication* app)
{
    if (g_object_get_data(G_OBJECT(app), "startup-folder-checked")) return;
    auto* frame = gtk_application_get_active_window(app);
    if (!frame) return;
    g_object_set_data(G_OBJECT(app), "startup-folder-checked", GINT_TO_POINTER(1));
    auto* pane = workspacePane(GTK_WIDGET(frame));
    if (workspaceFolder(pane)) return;
    auto folders = Preferences::get().workspaceFolders();
    if (folders.empty()) return;
    gtk_widget_show(pane);
    auto last = Preferences::get().lastFolder();
    if (std::find(folders.begin(), folders.end(), last) == folders.end()) return;
    auto* folder = g_file_new_for_uri(last.c_str());
    if (g_file_query_file_type(folder, G_FILE_QUERY_INFO_NONE, nullptr) == G_FILE_TYPE_DIRECTORY)
        setWorkspaceFolder(pane, folder, false);
    g_object_unref(folder);
}

void activate(GtkApplication* app, gpointer)
{
    restoreAtStartup(app);
    if (auto* active = gtk_application_get_active_window(app))
        gtk_window_present(active);
    else
        showWindow(app, nullptr);
    restoreStartupFolder(app);
}

void openFiles(GtkApplication* app, GFile** files, gint count, const gchar*, gpointer)
{
    restoreAtStartup(app);
    for (gint i = 0; i < count; ++i)
        showWindow(app, files[i]);
    restoreStartupFolder(app);
}

gint commandLine(GApplication* application, GApplicationCommandLine* command, gpointer)
{
    auto* options = g_application_command_line_get_options_dict(command);
    guint64 line = 0;
    const char* number = nullptr;
    if (g_variant_dict_lookup(options, "line", "&s", &number) &&
        !g_ascii_string_to_unsigned(number, 10, 1, G_MAXINT64, &line, nullptr))
    {
        g_application_command_line_printerr(command, "Line numbers start at 1.\n");
        return 2;
    }
    auto* app = GTK_APPLICATION(application);
    bool wait = g_variant_dict_contains(options, "wait");
    auto* localCaller = g_application_command_line_get_is_remote(command) ? nullptr :
        static_cast<LauncherWait*>(g_object_get_data(G_OBJECT(app), "launcher-wait"));
    std::shared_ptr<GApplicationCommandLine> request;
    if (wait)
    {
        if (localCaller) localCaller->detachStreams();
        request.reset(G_APPLICATION_COMMAND_LINE(g_object_ref(command)), [localCaller](auto* cmd) {
            g_object_unref(cmd);
            if (localCaller) localCaller->finish(0);
        });
    }
    auto waitForTab = [&](EditorTab* tab) {
        if (tab && request)
            tab->waiters.push_back(request);
    };
    auto openPath = [&](const char* path) {
        auto* file = g_application_command_line_create_file_for_arg(command, path);
        openDocument(app, file, nullptr, wait || g_variant_dict_contains(options, "newifmissing") ? MissingFile::NewTab : MissingFile::Ask);
        auto* frame = gtk_application_get_active_window(app);
        auto* tab = frame ? currentTab(frame) : nullptr;
        if (tab && tab->file && g_file_equal(file, tab->file)) waitForTab(tab);
        if (line && tab && tab->file && g_file_equal(file, tab->file))
        {
            auto row = std::min<Scintilla::Line>(line, tab->editor.LineCount()) - 1;
            revealPosition(tab->editor, tab->editor.PositionFromLine(row));
        }
        g_object_unref(file);
    };
    const char* path = nullptr;
    g_variant_dict_lookup(options, "path", "^&ay", &path);
    gchar** files = nullptr;
    g_variant_dict_lookup(options, G_OPTION_REMAINING, "^aay", &files);
    if (!path && (!files || !files[0]))
    {
        g_application_activate(application);
        auto* frame = gtk_application_get_active_window(app);
        if (frame) waitForTab(currentTab(frame));
    }
    else
    {
        restoreAtStartup(app);
        if (path) openPath(path);
        for (auto** file = files; file && *file; ++file) openPath(*file);
        restoreStartupFolder(app);
    }
    g_strfreev(files);
    return 0;
}

}

GtkApplication* createRevPadApplication()
{
    registerCustomLexers();
    auto* app = gtk_application_new("org.revpad.Editor", static_cast<GApplicationFlags>(G_APPLICATION_HANDLES_OPEN | G_APPLICATION_HANDLES_COMMAND_LINE));
#ifdef __APPLE__
    g_object_set(app, "register-session", TRUE, nullptr);
#endif
    g_signal_connect(app, "command-line", G_CALLBACK(commandLine), nullptr);
    g_signal_connect(app, "activate", G_CALLBACK(activate), nullptr);
    g_signal_connect(app, "open", G_CALLBACK(openFiles), nullptr);
    g_signal_connect(app, "startup", G_CALLBACK(onStartup), nullptr);
    g_application_add_main_option(G_APPLICATION(app), G_OPTION_REMAINING, 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_FILENAME_ARRAY,
        "Files or directories to open", "FILE…");
    g_application_add_main_option(G_APPLICATION(app), "path", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_FILENAME,
        "Open a file or directory", "PATH");
    g_application_add_main_option(G_APPLICATION(app), "line", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_STRING,
        "Go to a one-based line in each opened file", "NUMBER");
    g_application_add_main_option(G_APPLICATION(app), "newifmissing", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE,
        "Open a named unsaved tab for a missing file", nullptr);
    g_application_add_main_option(G_APPLICATION(app), "wait", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE,
        "Wait until the opened documents close", nullptr);
    g_application_add_main_option(G_APPLICATION(app), "multiple", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE,
        "Open a separate RevPad instance", nullptr);
    g_application_add_main_option(G_APPLICATION(app), "version", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE,
        "Print the RevPad version", nullptr);
    g_signal_connect(app, "handle-local-options", G_CALLBACK(+[](GApplication* application, GVariantDict* options, gpointer) -> gint {
        if (g_variant_dict_contains(options, "multiple"))
            g_application_set_flags(application, static_cast<GApplicationFlags>(
                g_application_get_flags(application) | G_APPLICATION_NON_UNIQUE));
        if (!g_variant_dict_contains(options, "version"))
            return -1;
#ifdef __APPLE__
        g_print("RevPad %s (macOS)\n", REVPAD_VERSION);
#else
        g_print("RevPad %s (Linux)\n", REVPAD_VERSION);
#endif
        return 0;
    }), nullptr);
    return app;
}
