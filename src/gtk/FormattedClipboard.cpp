#include "FormattedClipboard.h"
#include <string>
#include <string_view>
#include <cstdio>
#include "ScintillaTypes.h"
#include "ScintillaCall.h"

#ifdef __APPLE__
bool copyToMacClipboard(std::string_view plain, std::string_view html);
#endif

namespace
{
struct Contents
{
    std::string plain;
    std::string html = "<meta charset=\"utf-8\"><pre>";
};

std::string color(int bgr)
{
    char rgb[8];
    std::snprintf(rgb, sizeof(rgb), "#%02x%02x%02x", bgr & 255, (bgr >> 8) & 255, (bgr >> 16) & 255);
    return rgb;
}

void appendRange(Contents& result, Scintilla::ScintillaCall& editor, Scintilla::Position start, Scintilla::Position end)
{
    auto text = editor.StringOfRange({start, end});
    result.plain += text;
    for (auto pos = start; pos < end;)
    {
        const auto style = editor.StyleIndexAt(pos);
        auto next = pos + 1;
        while (next < end && editor.StyleIndexAt(next) == style)
            ++next;
        result.html += "<span style=\"color:" + color(editor.StyleGetFore(style)) +
            ";background-color:" + color(editor.StyleGetBack(style));
        if (editor.StyleGetBold(style)) result.html += ";font-weight:bold";
        if (editor.StyleGetItalic(style)) result.html += ";font-style:italic";
        if (editor.StyleGetUnderline(style)) result.html += ";text-decoration:underline";
        result.html += "\">";
        auto* escaped = g_markup_escape_text(text.data() + (pos - start), next - pos);
        result.html += escaped;
        g_free(escaped);
        result.html += "</span>";
        pos = next;
    }
}
}

void copyFormatted(GtkWidget* widget, Scintilla::ScintillaCall& editor, bool cut)
{
    if (cut && editor.ReadOnly())
        return;
    auto* result = new Contents;
    const bool wholeLine = editor.Selections() == 1 && editor.SelectionEmpty();
    const auto line = editor.LineFromPosition(editor.CurrentPos());
    for (int i = 0; i < editor.Selections(); ++i)
    {
        const auto start = wholeLine ? editor.PositionFromLine(line) : editor.SelectionNStart(i);
        const auto end = wholeLine ? start + editor.LineLength(line) : editor.SelectionNEnd(i);
        if (end <= start) continue;
        if (!result->plain.empty())
        {
            result->plain += '\n';
            result->html += '\n';
        }
        appendRange(*result, editor, start, end);
    }
    if (result->plain.empty())
    {
        delete result;
        return;
    }
    result->html += "</pre>";
#ifdef __APPLE__
    const bool success = copyToMacClipboard(result->plain, result->html);
    delete result;
    if (!success)
        return;
#else
    auto* list = gtk_target_list_new(nullptr, 0);
    gtk_target_list_add_text_targets(list, 0);
    gtk_target_list_add(list, gdk_atom_intern_static_string("text/html"), 0, 1);
    gint count;
    auto* targets = gtk_target_table_new_from_list(list, &count);
    auto* clipboard = gtk_widget_get_clipboard(widget, GDK_SELECTION_CLIPBOARD);
    auto success = gtk_clipboard_set_with_data(clipboard, targets, count,
        [](GtkClipboard*, GtkSelectionData* data, guint type, gpointer payload) {
            auto& content = *static_cast<Contents*>(payload);
            if (type == 1)
                gtk_selection_data_set(data, gtk_selection_data_get_target(data), 8,
                    reinterpret_cast<const guchar*>(content.html.data()), content.html.size());
            else
                gtk_selection_data_set_text(data, content.plain.data(), content.plain.size());
        }, [](GtkClipboard*, gpointer payload) { delete static_cast<Contents*>(payload); }, result);
    gtk_target_table_free(targets, count);
    gtk_target_list_unref(list);
    if (!success)
    {
        delete result;
        return;
    }
    gtk_clipboard_set_can_store(clipboard, nullptr, 0);
#endif
    if (cut)
    {
        if (wholeLine)
            editor.DeleteRange(editor.PositionFromLine(line), editor.LineLength(line));
        else
            editor.Clear();
    }
}
