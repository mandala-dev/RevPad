#include "SpellCheck.h"

#include <glib.h>
#include "SciLexer.h"
#include <algorithm>
#include <hunspell.h>

#include <filesystem>
#include <fstream>
#include <set>
#include <map>
#include <memory>

namespace
{
using Dictionaries = std::map<std::string, std::filesystem::path>;

const Dictionaries& dictionaries()
{
    static const auto result = [] {
        Dictionaries found;
        std::vector<std::filesystem::path> directories;
        if (auto* env = g_getenv("DICPATH"))
        {
            auto** paths = g_strsplit(env, G_SEARCHPATH_SEPARATOR_S, -1);
            for (auto** path = paths; *path; ++path)
                if (**path) directories.emplace_back(*path);
            g_strfreev(paths);
        }
        directories.emplace_back(std::filesystem::path(g_get_user_data_dir()) / "hunspell");
#ifdef __APPLE__
        directories.emplace_back(std::filesystem::path(g_get_home_dir()) / "Library/Spelling");
        directories.emplace_back("/Library/Spelling");
#endif
        for (auto path = g_get_system_data_dirs(); *path; ++path)
            for (auto name : {"hunspell", "myspell/dicts"})
                directories.emplace_back(std::filesystem::path(*path) / name);
        for (const auto& directory : directories)
        {
            std::error_code error;
            std::filesystem::directory_iterator it(directory, error), end;
            for (; !error && it != end; it.increment(error))
            {
                auto path = it->path();
                if (path.extension() != ".dic") continue;
                auto aff = path;
                aff.replace_extension(".aff");
                std::error_code existsError;
                if (std::filesystem::is_regular_file(aff, existsError))
                    found.try_emplace(path.stem().string(), path);
            }
        }
        return found;
    }();
    return result;
}

std::unique_ptr<Hunhandle, decltype(&Hunspell_destroy)> dictionary(nullptr, Hunspell_destroy);
std::string selected;
std::map<std::string, std::set<std::string>> ignoredWords;

std::filesystem::path personalDictionary()
{
    return std::filesystem::path(g_get_user_data_dir()) / "revpad" / "spelling" / (selected + ".txt");
}

void acceptWord(const std::string& word)
{
    char* encoded = g_convert(word.data(), word.size(), Hunspell_get_dic_encoding(dictionary.get()), "UTF-8", nullptr, nullptr, nullptr);
    if (encoded) Hunspell_add(dictionary.get(), encoded);
    g_free(encoded);
}

}

std::vector<std::string> spellingLanguages()
{
    std::vector<std::string> names;
    for (const auto& entry : dictionaries()) names.push_back(entry.first);
    return names;
}

std::string spellingLanguage()
{
    if (!selected.empty()) return selected;
    for (auto lang = g_get_language_names(); *lang; ++lang)
        if (dictionaries().contains(*lang)) return *lang;
    if (dictionaries().contains("en_US")) return "en_US";
    return dictionaries().empty() ? "" : dictionaries().begin()->first;
}

bool setSpellingLanguage(const std::string& language)
{
    if (dictionary && language == selected) return true;
    auto it = dictionaries().find(language);
    if (it == dictionaries().end()) return false;
    auto aff = it->second;
    aff.replace_extension(".aff");
    auto* handle = Hunspell_create(aff.c_str(), it->second.c_str());
    if (!handle) return false;
    dictionary.reset(handle);
    selected = language;
    std::ifstream input(personalDictionary());
    for (std::string word; std::getline(input, word);) acceptWord(word);
    for (const auto& word : ignoredWords[selected]) acceptWord(word);
    return true;
}

void checkVisibleSpelling(Scintilla::ScintillaCall& editor, bool enabled, bool includeUppercase, bool commentsOnly)
{
    const auto previous = editor.IndicatorCurrent();
    editor.SetIndicatorCurrent(spellingIndicator);
    if (!enabled)
        editor.IndicatorClearRange(0, editor.Length());
    else if (dictionary || setSpellingLanguage(spellingLanguage()))
    {
        auto top = editor.FirstVisibleLine();
        auto start = editor.PositionFromLine(editor.DocLineFromVisible(top));
        auto bottom = editor.DocLineFromVisible(top + editor.LinesOnScreen() + 1);
        auto end = bottom < 0 || bottom >= editor.LineCount() ? editor.Length() : editor.LineEndPosition(bottom);
        editor.IndicatorClearRange(start, end - start);
        editor.IndicSetStyle(spellingIndicator, Scintilla::IndicatorStyle::Squiggle);
        editor.IndicSetFore(spellingIndicator, 0x4848e0);
        auto text = editor.StringOfRange({start, end});
        const char* encoding = Hunspell_get_dic_encoding(dictionary.get());
        static GRegex* words = g_regex_new("[\\p{L}\\p{M}\\p{N}]+(?:['’][\\p{L}\\p{M}\\p{N}]+)*", G_REGEX_OPTIMIZE, GRegexMatchFlags(0), nullptr);
        GMatchInfo* match = nullptr;
        g_regex_match_full(words, text.data(), text.size(), 0, GRegexMatchFlags(0), &match, nullptr);
        while (g_match_info_matches(match))
        {
            int from, to;
            g_match_info_fetch_pos(match, 0, &from, &to);
            bool skip = false;
            for (auto* c = text.data() + from; c < text.data() + to; c = g_utf8_next_char(c))
            {
                auto letter = g_utf8_get_char(c);
                if (g_unichar_isdigit(letter) || (!includeUppercase && c != text.data() + from && g_unichar_isupper(letter)))
                {
                    skip = true;
                    break;
                }
            }
            if (!skip && editor.TagsOfStyle(editor.StyleIndexAt(start + from)).find("keyword") != std::string::npos) skip = true;
            if (commentsOnly && !skip)
            {
                auto lexer = editor.Lexer();
                auto style = editor.StyleIndexAt(start + from);
                if (lexer == SCLEX_MARKDOWN)
                    skip = style == SCE_MARKDOWN_LINK || style == SCE_MARKDOWN_CODE ||
                           style == SCE_MARKDOWN_CODE2 || style == SCE_MARKDOWN_CODEBK;
                else if (lexer > SCLEX_NULL && lexer != SCLEX_INDENT)
                {
                    auto name = editor.NameOfStyle(style) + " " + editor.TagsOfStyle(style);
                    std::transform(name.begin(), name.end(), name.begin(), g_ascii_tolower);
                    skip = name.find("comment") == name.npos && name.find("string") == name.npos &&
                           name.find("text") == name.npos && name.find("doc") == name.npos;
                }
            }
            if (!skip)
            {
                auto* word = g_convert(text.data() + from, to - from, encoding, "UTF-8", nullptr, nullptr, nullptr);
                if (word && !Hunspell_spell(dictionary.get(), word))
                    editor.IndicatorFillRange(start + from, to - from);
                g_free(word);
            }
            g_match_info_next(match, nullptr);
        }
        g_match_info_free(match);
    }
    editor.SetIndicatorCurrent(previous);
}

std::vector<std::string> spellingSuggestions(const std::string& word)
{
    std::vector<std::string> result;
    if (!dictionary) return result;
    auto encoding = Hunspell_get_dic_encoding(dictionary.get());
    auto* encoded = g_convert(word.data(), word.size(), encoding, "UTF-8", nullptr, nullptr, nullptr);
    if (!encoded) return result;
    char** suggestions = nullptr;
    int count = Hunspell_suggest(dictionary.get(), &suggestions, encoded);
    for (int i = 0; i < count; ++i)
    {
        auto* utf8 = g_convert(suggestions[i], -1, "UTF-8", encoding, nullptr, nullptr, nullptr);
        if (utf8) result.emplace_back(utf8);
        g_free(utf8);
    }
    Hunspell_free_list(dictionary.get(), &suggestions, count);
    g_free(encoded);
    return result;
}

bool acceptSpelling(const std::string& word, bool permanent)
{
    if (!dictionary || word.empty()) return false;
    if (permanent)
    {
        auto path = personalDictionary();
        if (g_mkdir_with_parents(path.parent_path().c_str(), 0700) != 0) return false;
        std::ofstream output(path, std::ios::app);
        output << word << '\n';
        output.close();
        if (!output) return false;
    }
    ignoredWords[selected].insert(word);
    acceptWord(word);
    return true;
}
