#include "Language.h"
#include "../SyntaxPalette.h"
#include "../LanguageDetection.h"
#include "../EditorHistory.h"
#include "ILexer.h"
#include "Lexilla.h"
#include "Scintilla.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <sstream>
#include <fstream>
#include <filesystem>
#include <map>
#include <set>
#include <glib.h>

extern Lexilla::LexerModule lmAhk, lmLog, lmSimple, lmSnippets;

namespace
{
struct CommentEntry { std::string_view language; const char *line, *begin, *end; int atStart; };
struct Mapping { std::string_view key; const char* value; };
struct Property { std::string_view lexer; const char* key; const char* value; };
struct ColorPair { int original, dark; };
struct Style { std::string_view owner; int index, fore, back, flags; const char *name, *font; int size, filled; };
struct IndexedValue { std::string_view owner; int index; const char* value; };
#include "LanguageData.inc"

template<size_t N>
const char* lookup(const Mapping (&table)[N], std::string_view key)
{
    for (const auto& entry : table)
        if (entry.key == key)
            return entry.value;
    return "";
}

int integer(std::string_view text, int base, int fallback)
{
    int result = 0;
    auto parsed = std::from_chars(text.data(), text.data() + text.size(), result, base);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() ? result : fallback;
}

int configuredColor(std::string_view value, int fallback)
{
    if (value.size() != 6) return fallback;
    int rgb = integer(value, 16, -1);
    return rgb < 0 ? fallback : ((rgb >> 16) | (rgb & 0xff00) | ((rgb & 0xff) << 16));
}

}

int darkColor(int color)
{
    for (const auto& pair : darkSubstitutions)
        if (pair.original == color) return pair.dark;
    const int r = color & 255, g = (color >> 8) & 255, b = color >> 16;
    double light = (std::min({r, g, b}) + std::max({r, g, b})) / 510.0;
    double target = std::clamp(1.0 - light, 0.05, 0.90);
    double range = std::min(light, 1.0 - light);
    double scale = range ? std::min(target, 1.0 - target) / range : 0;
    auto convert = [&](int v) { return std::clamp(static_cast<int>(std::lround(255 * target + (v - 255 * light) * scale)), 0, 255); };
    return convert(r) | (convert(g) << 8) | (convert(b) << 16);
}

namespace
{
int darkForeground(int foreground, int background, int flags)
{
    if (background == 0xffffff)
        switch (foreground)
        {
            case 0xff0000: return (flags & 1) ? 0xffaae2 : 0xffc99f;
            case 0xb00000: return 0xe5dc69;
            case 0x808080: return 0xbfe691;
            case 0x0080ff: return 0x77cbff;
            case 0x008000: return 0x9eab8d;
        }
    return darkColor(foreground);
}


}

void registerCustomLexers()
{
    static const bool registered = [] {
        for (auto* lexer : {&lmAhk, &lmLog, &lmSimple, &lmSnippets})
            AddStaticLexerModule(lexer);
        return true;
    }();
    (void)registered;
}

static std::string_view builtInLanguage(std::string_view filename)
{
    std::string lower(filename);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](char c) { return g_ascii_tolower(c); });
    std::string_view language = lookup(filenames, lower);
    auto dot = lower.find_last_of('.');
    if (language.empty() && dot != lower.npos)
        language = lookup(extensions, std::string_view(lower).substr(dot + 1));
    return language;
}

namespace
{
std::string_view trimIni(std::string_view text)
{
    auto first = text.find_first_not_of(" \t\r");
    if (first == text.npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
}

template<typename Visitor>
void readLanguageFile(const std::filesystem::path& path, Visitor& visit)
{
    std::ifstream input(path);
    std::string section;
    for (std::string raw; std::getline(input, raw);)
    {
        std::string_view line(raw);
        if (line.starts_with("\xef\xbb\xbf")) line.remove_prefix(3);
        line = trimIni(line);
        if (line.empty() || line.front() == ';' || line.front() == '#') continue;
        if (line.front() == '[' && line.back() == ']')
        {
            section = trimIni(line.substr(1, line.size() - 2));
            std::transform(section.begin(), section.end(), section.begin(), g_ascii_tolower);
            continue;
        }
        auto equals = line.find('=');
        if (equals != line.npos)
            visit(std::string_view(section), trimIni(line.substr(0, equals)), trimIni(line.substr(equals + 1)));
    }
}

bool sameName(std::string_view a, std::string_view b)
{
    return a.size() == b.size() && (a.empty() || !g_ascii_strncasecmp(a.data(), b.data(), a.size()));
}

template<typename Visitor>
void forEachPattern(std::string_view list, Visitor visit)
{
    while (!list.empty())
    {
        auto sep = list.find(';');
        auto pattern = trimIni(list.substr(0, sep));
        if (!pattern.empty()) visit(pattern);
        if (sep == list.npos) break;
        list.remove_prefix(sep + 1);
    }
}
struct LanguageBinding
{
    const char* name = "";
    const char* section = "";
    const char* lexer = "";
    const char* id = "";
};

struct ConfigRow { std::string section, key, value; };
struct LanguageConfig
{
    std::vector<ConfigRow> rows;
    std::map<std::string_view, LanguageBinding> bindings;
};

std::shared_ptr<const LanguageConfig> languageConfig()
{
    using Stamp = std::pair<std::filesystem::file_time_type, std::uintmax_t>;
    using Files = std::vector<std::pair<std::filesystem::path, Stamp>>;
    const auto directory = std::filesystem::path(g_get_user_config_dir()) / "revpad";
    Files files;
    auto append = [&](const std::filesystem::path& path) {
        std::error_code error;
        auto time = std::filesystem::last_write_time(path, error);
        if (error) return;
        auto size = std::filesystem::file_size(path, error);
        if (!error) files.emplace_back(path, Stamp{time, size});
    };
    std::error_code error;
    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
        if (it->path().extension() == ".bplex") append(it->path());
    std::sort(files.begin(), files.end());
    append(directory / "userconfig");
    static Files previous;
    static std::shared_ptr<const LanguageConfig> cached;
    if (cached && previous == files) return cached;
    auto config = std::make_shared<LanguageConfig>();
    auto row = [&](auto section, auto key, auto value) {
        config->rows.push_back({std::string(section), std::string(key), std::string(value)});
    };
    for (const auto& file : files) readLanguageFile(file.first, row);
    std::map<std::string_view, std::string_view> variables;
    for (const auto& var : languageVariables) variables[var.key] = var.value;
    for (const auto& entry : config->rows)
        if (entry.section == "variables") variables[entry.key] = entry.value;
    for (auto& entry : config->rows)
    {
        if (entry.section != "language" && entry.section != "filelanguage" && entry.section != "autolanguage" &&
            entry.section != "lexers" && !(entry.key.size() > 5 && sameName(std::string_view(entry.key).substr(0, 5), "style"))) continue;
        if (entry.section == "variables") continue;
        auto& value = entry.value;
        for (size_t pos = 0; (pos = value.find("$(", pos)) != value.npos;)
        {
            auto end = value.find(')', pos + 2);
            if (end == value.npos) break;
            auto var = variables.find(std::string_view(value).substr(pos + 2, end - pos - 2));
            if (var == variables.end()) { pos = end + 1; continue; }
            value.replace(pos, end + 1 - pos, var->second);
            pos += var->second.size();
        }
    }
    // Tabs and controls retain language names across configuration reloads.
    auto intern = [](std::string_view value) { return g_intern_string(std::string(value).c_str()); };
    for (const auto& entry : config->rows)
    {
        if (entry.section != "lexers") continue;
        LanguageBinding binding;
        binding.section = intern(entry.key);
        for (const auto& def : config->rows)
            if (sameName(def.section, entry.key))
            {
                if (sameName(def.key, "LexerName")) binding.lexer = intern(def.value);
                if (sameName(def.key, "Lexer")) binding.id = intern(def.value);
            }
        if (!*binding.id) binding.id = lookup(lexerIds, entry.key);
        if (!*binding.lexer)
        {
            for (const auto& engine : lexerSections)
                if (sameName(engine.value, entry.key)) binding.lexer = engine.key.data();
            if (std::string_view(binding.id) == "1100") binding.lexer = "bp_simple";
            if (std::string_view(binding.id) == "1101") binding.lexer = "bp_log";
            if (std::string_view(binding.id) == "1102") binding.lexer = "bp_ahk";
        }
        if (*binding.lexer)
            forEachPattern(entry.value, [&](auto name) {
                binding.name = intern(name);
                config->bindings[binding.name] = binding;
            });
    }
    previous = std::move(files);
    cached = std::move(config);
    return cached;
}

template<typename Visitor>
void readLanguageConfig(Visitor visit)
{
    auto config = languageConfig();
    for (const auto& row : config->rows)
        visit(std::string_view(row.section), std::string_view(row.key), std::string_view(row.value));
}

LanguageBinding bindingFor(std::string_view name)
{
    auto config = languageConfig();
    if (auto it = config->bindings.find(name); it != config->bindings.end()) return it->second;
    auto lexer = lookup(lexers, name);
    auto section = lookup(lexerSections, lexer);
    return {"", section, lexer, lookup(lexerIds, section)};
}

std::string_view canonicalLanguage(std::string_view name)
{
    for (const auto& entry : lexers)
        if (entry.key.size() == name.size() && !g_ascii_strncasecmp(entry.key.data(), name.data(), name.size()))
            return entry.key;
    auto config = languageConfig();
    for (const auto& [alias, binding] : config->bindings)
        if (sameName(name, alias)) return alias;
    return {};
}


}

std::string_view languageForFile(std::string_view filename)
{
    auto language = builtInLanguage(filename);
    auto dot = filename.rfind('.');
    if (!language.empty() || dot == filename.npos) return language;
    auto extension = filename.substr(dot + 1);
    readLanguageConfig([&](auto section, auto key, auto value) {
        if (section != "language" || !language.empty()) return;
        forEachPattern(value, [&](auto ext) {
            if (sameName(ext, extension)) language = canonicalLanguage(key);
        });
    });
    return language;
}

LanguageMenuSettings languageMenuSettings(std::string_view language)
{
    LanguageMenuSettings settings;
    readLanguageConfig([&](auto section, auto key, auto value) {
        if (!sameName(language, key)) return;
        if (section == "language") settings.extensions = value;
        if (section == "hiddenlangs") settings.hidden = true;
    });
    return settings;
}

std::string_view detectDocumentLanguage(std::string_view filename, std::string_view path, Scintilla::ScintillaCall& editor)
{
    std::string_view byPath, byName, byExtension, automatic;
    auto dot = filename.rfind('.');
    auto extension = dot == filename.npos ? std::string_view{} : filename.substr(dot + 1);
    std::map<std::string_view, std::vector<std::pair<bool, std::string>>> rules;
    bool checkContent = false;
    readLanguageConfig([&](std::string_view section, std::string_view key, std::string_view value) {
        if (section == "pathlanguage")
        {
            auto split = value.find('*');
            if (split != value.npos && !path.empty() && sameName(path, value.substr(0, split)))
                byPath = canonicalLanguage(value.substr(split + 1));
        }
        else if (section == "language" || section == "autolanguage" || section == "filelanguage")
        {
            auto lang = canonicalLanguage(key);
            if (lang.empty()) return;
            forEachPattern(value, [&](std::string_view pattern) {
                if (section == "filelanguage" && sameName(filename, pattern.substr(pattern.find_last_of("/\\") + 1)))
                    byName = lang;
                else if (sameName(extension, pattern))
                {
                    if (section == "language" && byExtension.empty()) byExtension = lang;
                    if (section == "autolanguage") automatic = lang;
                }
            });
        }
        else if (section.starts_with("lang_"))
        {
            auto lang = canonicalLanguage(section.substr(5));
            if (lang.empty()) return;
            if (sameName(key, "DetectionStringExts"))
                forEachPattern(value, [&](auto ext) { if (sameName(ext, extension)) checkContent = true; });
            else if (!value.empty() && (sameName(key, "DetectionString+") || sameName(key, "DetectionString-")))
                rules[lang].emplace_back(key.back() == '+', value);
        }
    });
    auto language = byPath;
    if (language.empty()) language = byName;
    if (language.empty()) language = builtInLanguage(filename);
    if (language.empty()) language = byExtension;
    if (language.empty()) language = automatic;
    if (!language.empty() && !checkContent) return language;
    auto line = editor.StringOfRange({0, editor.LineEndPosition(0)});
    for (const auto& rule : defaultLexDetectStrings)
        if (rule.lang.front() == '+' ? line.find(rule.firstLine) != line.npos : line.starts_with(rule.firstLine))
            return std::string_view(rule.lang).substr(1);
    for (const auto& [lang, markers] : rules)
        for (const auto& [anywhere, marker] : markers)
            if (anywhere ? line.find(marker) != line.npos : line.starts_with(marker)) return lang;
    return language;
}

static const char* syntaxSection(std::string_view language)
{
    return bindingFor(language).section;
}

std::string syntaxSectionHeader(std::string_view language)
{
    auto binding = bindingFor(language);
    return "[" + std::string(binding.section) + "]\nLexer=" + binding.id + "\nLexerName=" + binding.lexer + "\n";
}

std::map<int, SyntaxStyle> defaultSyntaxStyles(std::string_view language)
{
    auto lexer = bindingFor(language).lexer;
    std::map<int, SyntaxStyle> result;
    for (const auto& style : styles)
        if (style.owner == lexer)
            result[style.index] = {style.name, style.font, style.fore, style.back, style.flags, style.size, style.filled != 0};
    return result;
}

std::map<int, SyntaxStyle> userSyntaxStyles(std::string_view language)
{
    std::map<int, SyntaxStyle> result;
    std::map<int, SyntaxStyle> defaults;
    auto owner = syntaxSection(language);
    readLanguageConfig([&](auto section, auto key, auto value) {
        if (!sameName(owner, section) || key.size() <= 5 || !sameName(key.substr(0, 5), "style")) return;
        int index = integer(key.substr(5), 10, -1);
        if (defaults.empty()) defaults = defaultSyntaxStyles(language);
        auto it = defaults.find(index);
        if (index < 0 || index > 255) return;
        auto style = it == defaults.end() ? SyntaxStyle{std::to_string(index), "", 0, 0xffffff, 0, 0, false} : it->second;
        auto** parts = g_strsplit(std::string(value).c_str(), ";", -1);
        auto count = g_strv_length(parts);
        if (count > 0 && *parts[0]) style.name = parts[0];
        if (count > 1) style.fore = configuredColor(parts[1], style.fore);
        if (count > 2) style.back = configuredColor(parts[2], style.back);
        if (count > 3) style.font = parts[3];
        if (count > 4) style.flags = integer(parts[4], 10, 0);
        if (count > 5) style.size = integer(parts[5], 10, 0);
        if (count > 6) style.back = configuredColor(parts[6], style.back);
        if (count > 7) style.filled = *parts[7] != 0;
        g_strfreev(parts);
        result[index] = std::move(style);
    });
    return result;
}

namespace
{
struct LanguageOptions
{
    CommentStyle comments;
    std::map<int, std::string> words;
    std::map<std::string, std::string> properties;
    std::string completion, pattern, trim;
};

LanguageOptions optionsFor(std::string_view language)
{
    LanguageOptions result;
    result.completion = lookup(completionWords, language);
    result.pattern = lookup(functions, language);
    result.trim = lookup(functionTrim, language);
    for (const auto& entry : keywords)
        if (entry.owner == language) result.words[entry.index] = entry.value;
    for (const auto& entry : commentStyles)
        if (entry.language == language)
            result.comments = {entry.line, entry.begin, entry.end, entry.atStart};
    auto lexerSection = syntaxSection(language);
    readLanguageConfig([&](auto section, auto key, auto value) {
        if (sameName(section, lexerSection) && key.size() > 5 && sameName(key.substr(0, 5), "prop_"))
            result.properties[std::string(key.substr(5))] = value;
        if (!section.starts_with("lang_") || !sameName(section.substr(5), language)) return;
        auto withoutTilde = value.substr(0, value.find_last_not_of('~') + 1);
        if (sameName(key, "CommentLine")) result.comments.line = withoutTilde;
        else if (sameName(key, "CommentStreamStart")) result.comments.begin = withoutTilde;
        else if (sameName(key, "CommentStreamEnd")) result.comments.end = withoutTilde;
        else if (sameName(key, "CommentLineAtStart")) result.comments.atStart = integer(value, 10, 0) != 0;
        else if (sameName(key, "FunctionRegex")) result.pattern = withoutTilde;
        else if (sameName(key, "FunctionRegexTrim")) result.trim = withoutTilde;
        else if (sameName(key, "autocompletion")) result.completion = value;
        else if (key.size() > 8 && sameName(key.substr(0, 8), "keywords"))
        {
            int number = integer(key.substr(8), 10, 0);
            if (number > 0) result.words[number - 1] = value;
        }
    });
    return result;
}
}

CommentStyle configureLanguage(Scintilla::ScintillaCall& editor, std::string_view language, bool dark)
{
    const char* lexer = bindingFor(language).lexer;
    editor.SetILexer(*lexer ? CreateLexer(lexer) : nullptr);
    editor.SetLineEndTypesAllowed(static_cast<Scintilla::LineEndType>(editor.LineEndTypesSupported()));
    editor.ClearDocumentStyle();
    editor.SetProperty("fold", "1");
    for (const auto& property : properties)
        if (property.lexer == lexer)
            editor.SetProperty(property.key, property.value);
    if (language == "Go") editor.SetProperty("lexer.cpp.backquoted.strings", "1");
    auto options = optionsFor(language);
    for (const auto& [key, value] : options.properties) editor.SetProperty(key.c_str(), value.c_str());
    bool reviewDark = dark && SyntaxPalette::supports(language, std::string_view(lexer));
    auto configured = defaultSyntaxStyles(language);
    for (auto& [index, style] : userSyntaxStyles(language)) configured[index] = std::move(style);
    for (const auto& [index, style] : configured)
    {
        int fore = style.fore, back = style.back;
        if (dark)
        {
            fore = darkForeground(fore, back, style.flags);
            back = darkColor(back);
        }
        if (reviewDark)
        {
            fore = SyntaxPalette::foreground(language, index, fore);
            back = SyntaxPalette::background(language);
        }
        editor.StyleSetFore(index, fore);
        editor.StyleSetBack(index, back);
        if (index == 0)
        {
            editor.StyleSetFore(STYLE_DEFAULT, fore);
            editor.StyleSetBack(STYLE_DEFAULT, back);
            if (reviewDark) editor.StyleSetBack(STYLE_LINENUMBER, back);
        }
        if (!style.font.empty()) editor.StyleSetFont(index, style.font.c_str());
        if (style.size > 0) editor.StyleSetSize(index, style.size);
        editor.StyleSetBold(index, !reviewDark && (style.flags & 1));
        editor.StyleSetItalic(index, !reviewDark && (style.flags & 2));
        editor.StyleSetUnderline(index, !reviewDark && (style.flags & 4));
        editor.StyleSetEOLFilled(index, style.filled);
    }
    for (const auto& [index, words] : options.words)
        SyntaxPalette::setKeywords(editor, language, reviewDark, index, words.c_str());
    if (!*lexer)
        editor.StyleSetFore(0, dark ? 0xD9D1C9 : 0);
    editor.Colourise(0, -1);
    return options.comments;
}

std::vector<std::string_view> availableLanguages(bool includeHidden)
{
    std::set<std::string> installed;
    for (int i = 0; i < GetLexerCount(); ++i)
    {
        char name[128]{};
        GetLexerName(i, name, sizeof(name));
        installed.insert(name);
    }
    std::set<std::string_view> names;
    for (auto entry : lexers)
        if (!entry.key.empty() && installed.contains(entry.value))
            names.insert(entry.key);
    auto config = languageConfig();
    for (const auto& [name, binding] : config->bindings)
        if (installed.contains(binding.lexer)) names.insert(name);
    if (!includeHidden)
        readLanguageConfig([&](auto section, auto key, auto) {
            if (section == "hiddenlangs") names.erase(canonicalLanguage(key));
        });
    return {names.begin(), names.end()};
}

std::vector<std::string> languageWords(std::string_view language)
{
    std::vector<std::string> result;
    auto options = optionsFor(language);
    auto append = [&](const std::string& list) {
        std::istringstream input(list);
        for (std::string word; input >> word;) result.push_back(std::move(word));
    };
    append(options.completion);
    for (const auto& entry : options.words) append(entry.second);
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

std::vector<Snippet> languageSnippets(std::string_view language)
{
    std::map<std::string, std::string> entries;
    for (const auto& entry : snippets)
        if (entry.lexer == language)
            entries[entry.key] = entry.value;

    std::ifstream input(std::string(g_get_user_config_dir()) + "/revpad/autocomplete.ini");
    bool active = false;
    for (std::string line; std::getline(input, line);)
    {
        std::string_view row(line);
        if (row.starts_with("\xef\xbb\xbf")) row.remove_prefix(3);
        if (row.ends_with('\r')) row.remove_suffix(1);
        auto first = row.find_first_not_of(" \t");
        if (first == row.npos) continue;
        row.remove_prefix(first);
        if (row.starts_with('['))
        {
            auto end = row.find(']');
            active = end != row.npos && end - 1 == language.size() &&
                     !g_ascii_strncasecmp(row.data() + 1, language.data(), language.size());
            continue;
        }
        if (!active || g_ascii_strncasecmp(row.data(), "snippet_", 8) != 0)
            continue;
        auto separator = row.find('=');
        if (separator == row.npos) continue;
        auto key = row.substr(8, separator - 8);
        key = key.substr(0, key.find_last_not_of(" \t") + 1);
        if (key.empty()) continue;
        auto value = row.substr(separator + 1);
        if (!g_utf8_validate(key.data(), key.size(), nullptr) || !g_utf8_validate(value.data(), value.size(), nullptr)) continue;
        if (value.empty()) entries.erase(std::string(key));
        else entries[std::string(key)] = value;
    }
    std::vector<Snippet> result;
    for (const auto& [key, value] : entries)
        result.push_back({key, value});
    return result;
}

FunctionDefinition functionDefinition(std::string_view language)
{
    auto options = optionsFor(language);
    FunctionDefinition definition{std::move(options.pattern), {}};
    std::istringstream list(options.trim);
    for (std::string token; std::getline(list, token, ',');)
        if (!token.empty()) definition.trim.push_back(std::move(token));
    return definition;
}
