#include "Completion.h"
#include "Preferences.h"
#include "Language.h"
#include "SciLexer.h"
#include "ScintillaStructures.h"
#include <algorithm>
#include <set>
#include <cmath>
#include "../../ext/tinyexpr/tinyexpr.h"

namespace
{
bool identifier(char c)
{
    return g_ascii_isalnum(c) || c == '_' || static_cast<unsigned char>(c) >= 128;
}
std::string snippetPreview(const std::string& source)
{
    std::string preview;
    const char* cursor = source.c_str();
    while (*cursor && g_utf8_strlen(preview.c_str(), -1) < 40)
    {
        if (*cursor == '^')
        {
            ++cursor;
            if (g_ascii_isdigit(*cursor)) ++cursor;
        }
        else if (*cursor == '\\' && cursor[1] && static_cast<unsigned char>(cursor[1]) < 128)
        {
            ++cursor;
            if (*cursor == 'r' || *cursor == 'n' || *cursor == 't' || *cursor == 'b')
                preview += ' ';
            else
                preview += *cursor;
            ++cursor;
        }
        else
        {
            const char* next = g_utf8_next_char(cursor);
            preview.append(cursor, next);
            cursor = next;
        }
    }
    if (*cursor) preview += "…";
    return preview;
}

}

void Completion::refreshSnippets()
{
    snippets = languageSnippets(language);
}

void Completion::setLanguage(std::string_view name)
{
    language = name;
    words = languageWords(name);
    refreshSnippets();
    offeredSnippets.clear();
    editor.AutoCSetSeparator('\n');
    editor.AutoCSetTypeSeparator(0x1f);
    editor.AutoCSetOrder(Scintilla::Ordering::PerformSort);
    editor.AutoCSetIgnoreCase(true);
    fields.clear();
    editor.AutoCSetMaxWidth(60);
    editor.AutoCSetMaxHeight(12);
    editor.AutoCSetMulti(Scintilla::MultiAutoComplete::Each);
}

void Completion::suggest(bool manual)
{
    if (!fields.empty() || !editor.SelectionEmpty())
        return;
    auto end = editor.CurrentPos(), start = editor.WordStartPosition(end, true);
    if (!manual && (!Preferences::get().flag("automatic-completion", true) || end - start < 3 || editor.AutoCActive()))
        return;
    auto prefix = editor.StringOfRange({start,end});
    std::set<std::string> matches;
    auto add = [&](std::string_view candidate) {
        if (candidate.size() > prefix.size() && candidate.starts_with(prefix) && candidate.size() < 128)
            matches.emplace(candidate);
    };
    for (auto it = std::lower_bound(words.begin(), words.end(), prefix); it != words.end() && it->starts_with(prefix); ++it)
        add(*it);
    if (manual)
    {
        // Keep completion responsive on large files by looking near the caret.
        auto first = std::max<Scintilla::Position>(0, start - 131072);
        auto last = std::min<Scintilla::Position>(editor.Length(), end + 131072);
        auto text = editor.StringOfRange({first,last});
        for (size_t pos = 0; pos < text.size();)
        {
            if (!identifier(text[pos])) { ++pos; continue; }
            auto begin = pos++;
            while (pos < text.size() && identifier(text[pos])) ++pos;
            add(std::string_view(text).substr(begin, pos - begin));
        }
    }
    if (manual) snippets = languageSnippets(language);
    offeredSnippets.clear();
    for (const auto& snippet : snippets)
    {
        if (snippet.name.size() < prefix.size() || g_ascii_strncasecmp(snippet.name.c_str(), prefix.c_str(), prefix.size()))
            continue;
        auto label = snippet.name + ": " + snippetPreview(snippet.text);
        matches.erase(snippet.name);
        matches.insert(label);
        offeredSnippets.emplace(std::move(label), snippet.text);
    }
    if (!matches.empty())
    {
        std::string list;
        for (const auto& word : matches)
        {
            if (!list.empty()) list += '\n';
            list += word;
        }
        editor.AutoCSetOrder(Scintilla::Ordering::PerformSort);
        editor.AutoCShow(end - start, list.c_str());
    }
}

void Completion::suggestClosingTag()
{
    auto end = editor.CurrentPos();
    auto lexer = editor.Lexer();
    if ((lexer != SCLEX_HTML && lexer != SCLEX_XML) || end < 2 ||
        editor.CharAt(end - 2) != '<' || !editor.SelectionEmpty() || !fields.empty() ||
        !Preferences::get().flag("automatic-completion", true))
        return;

    if (editor.EndStyled() < end)
        editor.Colourise(editor.EndStyled(), end);
    auto currentStyle = editor.StyleIndexAt(end - 2);
    if (currentStyle == SCE_H_COMMENT || currentStyle == SCE_H_CDATA ||
        currentStyle == SCE_H_SINGLESTRING || currentStyle == SCE_H_DOUBLESTRING) return;
    Scintilla::TextToFindFull search{{end - 2, 0}, "<", {}};
    int closed = 0;
    while (editor.FindTextFull(Scintilla::FindOption::MatchCase, &search) >= 0)
    {
        auto pos = search.chrgText.cpMin;
        search.chrg.cpMin = pos;
        auto style = editor.PrimaryStyleFromStyle(editor.StyleIndexAt(pos));
        if (style != SCE_H_TAG && style != SCE_H_TAGUNKNOWN) continue;
        auto first = pos + 1;
        bool closing = editor.CharAt(first) == '/';
        if (closing) ++first;
        auto last = first;
        while (last < end && editor.StyleIndexAt(last) == editor.StyleIndexAt(first))
        {
            auto ch = editor.CharAt(last);
            if (g_ascii_isspace(ch) || ch == '/' || ch == '>' || ch == '<') break;
            ++last;
        }
        if (last == first) continue;
        auto name = editor.StringOfRange({first, last});
        if (lexer == SCLEX_HTML)
        {
            static constexpr std::string_view voidTags[] = {"area", "base", "br", "col", "embed", "hr", "img",
                "input", "link", "meta", "param", "source", "track", "wbr"};
            if (std::any_of(std::begin(voidTags), std::end(voidTags), [&](auto tag) {
                    return g_ascii_strcasecmp(name.c_str(), tag.data()) == 0;
                })) continue;
        }
        if (closing) { ++closed; continue; }
        auto bracket = last;
        while (bracket < end - 2)
        {
            auto bracketStyle = editor.StyleIndexAt(bracket);
            if (editor.CharAt(bracket) == '>' && bracketStyle != SCE_H_DOUBLESTRING &&
                bracketStyle != SCE_H_SINGLESTRING) break;
            ++bracket;
        }
        if (bracket == end - 2 || editor.CharAt(bracket - 1) == '/') continue;
        if (closed) { --closed; continue; }
        offeredSnippets.clear();
        editor.AutoCShow(0, (name + ">").c_str());
        return;
    }
}

bool Completion::suggestPath()
{
    if (!Preferences::get().flag("automatic-completion", true) || !fields.empty() || !editor.SelectionEmpty())
        return false;
    auto end = editor.CurrentPos();
    if (editor.WordEndPosition(end, true) != end) return false;
    auto start = editor.PositionFromLine(editor.LineFromPosition(end));
    auto line = editor.StringOfRange({start, end});
    size_t pathStart = std::string::npos;
    char quote = 0;
    for (size_t i = 0; i < line.size(); ++i)
    {
        char c = line[i];
        if (quote && c == quote) { quote = 0; pathStart = line.npos; continue; }
        if (!quote && (c == '\'' || c == '"')) { quote = c; pathStart = line.npos; continue; }
        if (!quote && g_ascii_isspace(c)) { pathStart = line.npos; continue; }
        if (pathStart != line.npos || (c != '/' && line.compare(i, 2, "~/") != 0)) continue;
        if (i == 0 || (quote && line[i - 1] == quote) ||
            (!quote && (g_ascii_isspace(line[i - 1]) || line[i - 1] == '=' || line[i - 1] == '(')))
            pathStart = i;
    }
    if (pathStart == line.npos) return false;
    auto raw = line.substr(pathStart);
    auto slash = raw.rfind('/');
    auto directory = raw.substr(0, slash + 1);
    auto prefix = raw.substr(slash + 1);
    if (editor.AutoCActive()) return true;
    if (directory.starts_with("~/")) directory.replace(0, 1, g_get_home_dir());
    GDir* dir = g_dir_open(directory.c_str(), 0, nullptr);
    if (!dir) return false;
    std::string list;
    auto deadline = g_get_monotonic_time() + 400 * G_TIME_SPAN_MILLISECOND;
    while (g_get_monotonic_time() < deadline)
    {
        const char* entry = g_dir_read_name(dir);
        if (!entry) break;
        std::string_view name(entry);
        if (!name.starts_with(prefix) || name.find_first_of("\n\r\x1f") != name.npos ||
            !g_utf8_validate(entry, -1, nullptr)) continue;
        if (!list.empty()) list += '\n';
        list += name;
    }
    g_dir_close(dir);
    if (list.empty()) return false;
    offeredSnippets.clear();
    editor.AutoCSetOrder(Scintilla::Ordering::PerformSort);
    editor.AutoCShow(prefix.size(), list.c_str());
    return true;
}

void Completion::suggestCalculation()
{
    if (!Preferences::get().flag("automatic-completion", true) || !fields.empty() || !editor.SelectionEmpty())
        return;
    auto end = editor.CurrentPos();
    auto start = editor.PositionFromLine(editor.LineFromPosition(end));
    if (end - start < 2) return;
    auto expression = editor.StringOfRange({start, end - 1});
    int error = 0;
    double value = te_interp(expression.c_str(), &error);
    if (error || !std::isfinite(value)) return;

    char decimal[G_ASCII_DTOSTR_BUF_SIZE + 320];
    g_ascii_formatd(decimal, sizeof(decimal), "%f", value);
    std::string list(decimal);
    if (value >= -0x1p63 && value < 0x1p63)
    {
        auto integer = static_cast<long long>(value);
        auto bits = static_cast<unsigned long long>(integer);
        auto* formats = g_strdup_printf("\n%lld\n0x%llX\n%#llo", integer, bits, bits);
        list += formats;
        g_free(formats);
    }
    offeredSnippets.clear();
    editor.AutoCSetOrder(Scintilla::Ordering::Custom);
    editor.AutoCShow(0, list.c_str());
}

void Completion::accept(std::string_view item, Scintilla::Position start)
{
    auto found = offeredSnippets.find(item);
    if (found == offeredSnippets.end()) return;
    auto source = found->second;
    editor.AutoCCancel();
    editor.SetSel(start, editor.CurrentPos());
    expand(source);
}

void Completion::insertSnippet(GtkWindow* parent)
{
    snippets = languageSnippets(language);
    if (snippets.empty())
        return;
    auto* dialog = gtk_dialog_new_with_buttons("Insert Snippet", parent, GTK_DIALOG_MODAL,
        "_Cancel", GTK_RESPONSE_CANCEL, "_Insert", GTK_RESPONSE_ACCEPT, nullptr);
    auto* combo = gtk_combo_box_text_new();
    for (auto& snippet : snippets)
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), snippet.name.data());
    gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), combo);
    gtk_widget_show(combo);
    auto response = gtk_dialog_run(GTK_DIALOG(dialog));
    int index = gtk_combo_box_get_active(GTK_COMBO_BOX(combo));
    gtk_widget_destroy(dialog);
    if (response == GTK_RESPONSE_ACCEPT && index >= 0)
        expand(snippets[index].text);
}

void Completion::expand(std::string_view source)
{
    fields.clear();
    auto start = editor.SelectionStart(), end = editor.SelectionEnd();
    auto line = editor.LineFromPosition(start);
    auto indent = editor.StringOfRange({editor.PositionFromLine(line), std::min(start, editor.LineIndentPosition(line))});
    auto eol = editor.EOLMode();
    const char* newline = eol == Scintilla::EndOfLine::CrLf ? "\r\n" : eol == Scintilla::EndOfLine::Cr ? "\r" : "\n";
    std::vector<Field> expanded;
    std::string text;
    for (size_t pos = 0; pos < source.size(); ++pos)
    {
        auto c = source[pos];
        if (source.substr(pos).starts_with("\\r\\n"))
        {
            text += newline;
            text += indent;
            pos += 3;
        }
        else if (c == '\\' && pos + 1 < source.size() && (source[pos + 1] == '^' || source[pos + 1] == '\\'))
            text += source[++pos];
        else if (source.substr(pos).starts_with("\\b"))
        {
            if (!text.empty())
            {
                auto* previous = g_utf8_find_prev_char(text.data(), text.data() + text.size());
                text.resize(previous - text.data());
                auto limit = start + static_cast<Scintilla::Position>(text.size());
                for (auto& field : expanded)
                {
                    field.start = std::min(field.start, limit);
                    field.end = std::min(field.end, limit);
                }
            }
            else if (start > 0) start = editor.PositionBefore(start);
            ++pos;
        }
        else if (c == '\\' && pos + 1 < source.size() && source[pos + 1] == 'n')
        {
            text += newline;
            text += indent;
            ++pos;
        }
        else if (c == '\\' && pos + 1 < source.size() && source[pos + 1] == 't')
        {
            if (editor.UseTabs()) text += '\t';
            else text.append(std::max(1, editor.Indent() ? editor.Indent() : editor.TabWidth()), ' ');
            ++pos;
        }
        else if (c == '^' && pos + 1 < source.size() && g_ascii_isdigit(source[pos + 1]))
        {
            auto index = pos + 1;
            int id = source[index++] - '0';
            auto close = source.find('^', index);
            if (close == source.npos) { text += c; continue; }
            auto first = start + static_cast<Scintilla::Position>(text.size());
            text += source.substr(index, close - index);
            expanded.push_back({id, first, start + static_cast<Scintilla::Position>(text.size())});
            pos = close;
        }
        else
            text += c;
    }
    editor.BeginUndoAction();
    editor.SetTargetRange(start, end);
    editor.ReplaceTarget(text);
    editor.EndUndoAction();
    fields = std::move(expanded);
    std::set<int> ids;
    bool final = false;
    for (const auto& field : fields)
        if (field.id == 0) final = true; else ids.insert(field.id);
    order.assign(ids.begin(), ids.end());
    if (!final)
        fields.push_back({0, editor.TargetEnd(), editor.TargetEnd()});
    order.push_back(0);
    current = 0;
    selectField();
}

void Completion::selectField()
{
    bool first = true;
    for (auto field : fields)
        if (field.id == order[current])
        {
            if (first) editor.SetSelection(field.end, field.start);
            else editor.AddSelection(field.end, field.start);
            first = false;
        }
    editor.ScrollCaret();
    if (order[current] == 0)
        fields.clear();
}

void Completion::modified(Scintilla::Position pos, Scintilla::Position length, bool insertion)
{
    if (fields.empty())
        return;
    // Leaving the active placeholders ends snippet navigation.
    bool inField = std::any_of(fields.begin(), fields.end(), [&](const Field& field) {
        return field.id == order[current] && pos >= field.start &&
               (insertion ? pos <= field.end : pos + length <= field.end);
    });
    if (!inField)
    {
        fields.clear();
        return;
    }
    for (auto& field : fields)
    {
        if (insertion)
        {
            bool active = field.id == order[current];
            if (field.start > pos || (field.start == pos && !active)) field.start += length;
            if (field.end > pos || (field.end == pos && active) || field.end < field.start) field.end += length;
        }
        else
        {
            auto shift = [&](auto point) { return point < pos ? point : std::max(pos, point - length); };
            field.start = shift(field.start);
            field.end = shift(field.end);
        }
    }
}

bool Completion::key(guint key, GdkModifierType modifiers)
{
    if (fields.empty())
        return false;
    if (key == GDK_KEY_Escape)
    {
        fields.clear();
        editor.SetEmptySelection(editor.CurrentPos());
        return true;
    }
    if ((key != GDK_KEY_Tab && key != GDK_KEY_ISO_Left_Tab) || (modifiers & (GDK_CONTROL_MASK | GDK_MOD1_MASK)))
        return false;
    current = std::clamp(current + ((modifiers & GDK_SHIFT_MASK) ? -1 : 1), 0, static_cast<int>(order.size()) - 1);
    selectField();
    return true;
}
