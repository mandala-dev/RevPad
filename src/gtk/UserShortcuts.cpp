#include "UserShortcuts.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>
#include <string_view>
#include <unordered_map>

namespace
{
std::string clean(std::string value)
{
    auto start = value.find_first_not_of(" \t\r");
    if (start == value.npos) return {};
    return value.substr(start, value.find_last_not_of(" \t\r") - start + 1);
}

using KeyAliases = std::unordered_map<std::string, guint>;

std::string uppercase(std::string key)
{
    std::transform(key.begin(), key.end(), key.begin(), g_ascii_toupper);
    return key;
}

guint hexNumber(std::string_view text)
{
    if (text.starts_with("0x") || text.starts_with("0X")) text.remove_prefix(2);
    guint number = 0;
    const auto end = text.data() + text.size();
    auto parsed = std::from_chars(text.data(), end, number, 16);
    return parsed.ec == std::errc{} && parsed.ptr == end ? number : 0;
}

guint virtualKey(guint code)
{
    if (code >= 0x70 && code <= 0x87) return GDK_KEY_F1 + code - 0x70;
    if (code >= 0x60 && code <= 0x69) return GDK_KEY_KP_0 + code - 0x60;
    if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9')) return gdk_keyval_to_lower(code);
    static const std::unordered_map<guint, guint> symbols{
        {0x08, GDK_KEY_BackSpace}, {0x09, GDK_KEY_Tab}, {0x0c, GDK_KEY_Clear},
        {0x0d, GDK_KEY_Return}, {0x13, GDK_KEY_Pause}, {0x14, GDK_KEY_Caps_Lock},
        {0x1b, GDK_KEY_Escape}, {0x20, GDK_KEY_space}, {0x21, GDK_KEY_Page_Up},
        {0x22, GDK_KEY_Page_Down}, {0x23, GDK_KEY_End}, {0x24, GDK_KEY_Home},
        {0x25, GDK_KEY_Left}, {0x26, GDK_KEY_Up}, {0x27, GDK_KEY_Right}, {0x28, GDK_KEY_Down},
        {0x29, GDK_KEY_Select}, {0x2a, GDK_KEY_Print}, {0x2b, GDK_KEY_Execute},
        {0x2c, GDK_KEY_Print}, {0x2d, GDK_KEY_Insert}, {0x2e, GDK_KEY_Delete}, {0x2f, GDK_KEY_Help},
        {0x5d, GDK_KEY_Menu}, {0x6a, GDK_KEY_KP_Multiply}, {0x6b, GDK_KEY_KP_Add},
        {0x6c, GDK_KEY_KP_Separator}, {0x6d, GDK_KEY_KP_Subtract}, {0x6e, GDK_KEY_KP_Decimal},
        {0x6f, GDK_KEY_KP_Divide}, {0x90, GDK_KEY_Num_Lock}, {0x91, GDK_KEY_Scroll_Lock},
        {0xa6, GDK_KEY_Back}, {0xa7, GDK_KEY_Forward}, {0xa8, GDK_KEY_Refresh},
        {0xa9, GDK_KEY_Stop}, {0xaa, GDK_KEY_Search}, {0xab, GDK_KEY_Favorites},
        {0xac, GDK_KEY_HomePage}, {0xad, GDK_KEY_AudioMute}, {0xae, GDK_KEY_AudioLowerVolume},
        {0xaf, GDK_KEY_AudioRaiseVolume}, {0xb0, GDK_KEY_AudioNext}, {0xb1, GDK_KEY_AudioPrev},
        {0xb2, GDK_KEY_AudioStop}, {0xb3, GDK_KEY_AudioPlay}, {0xb4, GDK_KEY_Mail},
        {0xba, GDK_KEY_semicolon}, {0xbb, GDK_KEY_equal}, {0xbc, GDK_KEY_comma},
        {0xbd, GDK_KEY_minus}, {0xbe, GDK_KEY_period}, {0xbf, GDK_KEY_slash},
        {0xc0, GDK_KEY_grave}, {0xdb, GDK_KEY_bracketleft}, {0xdc, GDK_KEY_backslash},
        {0xdd, GDK_KEY_bracketright}, {0xde, GDK_KEY_apostrophe}
    };
    auto found = symbols.find(code);
    return found == symbols.end() ? 0 : found->second;
}

guint keyValue(const std::string& value, const KeyAliases& aliases)
{
    if (value.empty()) return 0;
    if (auto match = aliases.find(uppercase(value)); match != aliases.end())
        return virtualKey(match->second);
    if (value.starts_with("0x") || value.starts_with("0X"))
    {
        auto character = hexNumber(value);
        return character && g_unichar_validate(character) ? gdk_keyval_to_lower(gdk_unicode_to_keyval(character)) : 0;
    }
    if (g_utf8_validate(value.c_str(), value.size(), nullptr) && g_utf8_strlen(value.c_str(), value.size()) == 1)
        return gdk_keyval_to_lower(gdk_unicode_to_keyval(g_utf8_get_char(value.c_str())));
    auto symbol = gdk_keyval_from_name(value.c_str());
    return symbol == GDK_KEY_VoidSymbol ? 0 : gdk_keyval_to_lower(symbol);
}

std::string actionName(const std::string& name)
{
    static const std::unordered_map<std::string, std::string> names{
        {"cmdDependencies", "dependencies"},
        {"cmdNextChangedFile", "next-changed-file"},
        {"cmdPrevChangedFile", "previous-changed-file"},
        {"cmdNextGitChange", "next-change"},
        {"cmdPrevGitChange", "previous-change"},
        {"cmdSettings", "configuration"},
        {"cmdCommandPalette", "palette"},
        {"cmdFileTree", "workspace"},
        {"cmdFindFile", "find-file"},
        {"cmdFindInFolder", "find-folder"},
        {"cmdExit", "quit"},
        {"cmdNew", "new"},
        {"cmdAutoComplete", "completion"},
        {"cmdGotoSymbol", "definition"},
        {"cmdClangReferences", "references"},
        {"cmdPeekDefinition", "peek"},
        {"cmdEditSelection", "multi-edit"},
        {"cmdEditEndOfSelectedLines", "line-ends"},
        {"cmdOpen", "open"},
        {"cmdSave", "save"},
        {"cmdSaveAll", "save-all"},
        {"cmdClose", "close"},
        {"cmdPrint", "print"},
        {"cmdLineWrap", "wrap"},
        {"cmdFindReplace", "find"},
        {"cmdFindNext", "find-next"},
        {"cmdFindPrev", "find-previous"},
        {"cmdFindSelectedNext", "find-selected-next"},
        {"cmdFindSelectedPrev", "find-selected-previous"},
        {"cmdCopy", "copy-formatted"},
        {"cmdCut", "cut-formatted"},
        {"cmdUppercase", "uppercase"},
        {"cmdLowercase", "lowercase"},
        {"cmdGotoLine", "goto"},
        {"cmdReload", "reload"},
        {"cmdPrevious", "back"},
        {"cmdNext", "forward"},
        {"cmdBookmarkNext", "next-bookmark"},
        {"cmdBookmarkPrev", "previous-bookmark"},
        {"cmdBookmarkToggle", "bookmark"},
        {"cmdLineUp", "move-up"},
        {"cmdLineDown", "move-down"},
        {"cmdLaunchConsole", "launch-terminal"},
        {"cmdLaunchExplorer", "launch-manager"},
        {"cmdPaste", "paste"},
        {"cmdPasteHistory", "paste-history"},
        {"cmdUndo", "undo"},
        {"cmdRedo", "redo"},
        {"cmdLineDuplicate", "duplicate"},
        {"cmdTabList", "tab-list"},
        {"cmdToggleTheme", "theme"},
        {"cmdToggleLineComment", "toggle-comment"},
        {"cmdZoom100", "zoom-reset"},
        {"cmdZoomIn", "zoom-in"},
        {"cmdZoomOut", "zoom-out"},
        {"cmdGotoBrace", "brace"},
        {"cmdCutPlain", "cut"},
        {"cmdCopyPlain", "copy"},
        {"cmdHeaderSource", "corresponding"},
        {"cmdSessionLast", "reopen"},
        {"cmdOpenFolder", "open-folder"},
        {"cmdMRUList", "recent-files"},
        {"cmdNewDefault", "new-defaults"},
        {"cmdSaveAuto", "auto-save"},
        {"cmdSaveAs", "save-as"},
        {"cmdCloseAll", "close-all"},
        {"cmdWriteProtect", "read-only"},
        {"cmdWhiteSpace", "whitespace"},
        {"cmdLinenumbers", "line-numbers"},
        {"cmdLoadAsEncoding", "reload-as"},
        {"cmdCodeStyle", "syntax-language"},
        {"cmdRegexCapture", "regex-capture"},
        {"cmdDelete", "delete-selection"},
        {"cmdSelectAll", "select-all"},
        {"cmdVerticalEdge", "right-margin"},
        {"cmdComment", "comment"},
        {"cmdUnComment", "uncomment"},
        {"cmdLineSplit", "split-lines"},
        {"cmdLineJoin", "join-lines"},
        {"cmdSort", "sort-lines"},
        {"cmdPrintNow", "print-now"},
        {"cmdPageSetup", "page-setup"},
        {"cmdTrim", "trim"},
        {"cmdTabs2Spaces", "tabs-to-spaces"},
        {"cmdSpaces2Tabs", "spaces-to-tabs"},
        {"cmdBookmarkClearAll", "clear-bookmarks"},
        {"cmdSessionLoad", "restore-session"},
        {"cmdSessionAutoLoad", "restore-on-start"},
        {"cmdSessionAutoSave", "save-session-drafts"},
        {"cmdFunctions", "functions"},
        {"cmdCloseAllButThis", "close-others"},
        {"cmdCopyPath", "copy-path"},
        {"cmdCopyName", "copy-name"},
        {"cmdCopyDir", "copy-dir"},
        {"cmdExplore", "launch-manager"},
        {"cmdExploreProperties", "file-properties"},
        {"cmdConfigShortcuts", "configure-shortcuts"},
        {"cmdFontOnly", "font"},
        {"cmdAutoBraces", "auto-braces"},
        {"cmdOpenSelection", "open-path"},
        {"cmdFileDelete", "delete-file"},
        {"cmdNewCopy", "new-copy"},
        {"cmdLineWrapIndent", "wrap-indent"},
        {"cmdAutocomplete", "automatic-completion"},
        {"cmdRemoveEmptyLines", "remove-empty"},
        {"cmdTail", "follow-file"},
        {"cmdFontSmoothing", "font-smoothing"},
        {"cmdShowGitChanges", "show-git-changes"},
        {"cmdRecentFolder", "recent-files"},
        {"cmdAutocompleteConfig", "configure-snippets"},
        {"cmdStyleConfigurator", "configure-styles"},
        {"cmdSpellCheck", "spell-check"},
        {"cmdSpellCheckCorrect", "spell-correct"},
        {"cmdSpellCheckLang", "spell-language"},
        {"cmdSpellCheckUpper", "spell-uppercase"},
        {"cmdSpellCheckAll", "spell-comments"},
        {"cmdNothing", "nothing"},
        {"cmdBuildProject", "build-project"},
        {"cmdCodeReview", "review"},
    };
    if (auto it = names.find(name); it != names.end()) return it->second;
    for (auto prefix : {std::string_view("cmdFoldLevel"), std::string_view("cmdLaunchCustom")})
        if (name.starts_with(prefix) && name.size() == prefix.size() + 1 && g_ascii_isdigit(name.back()))
            return std::string(prefix == "cmdFoldLevel" ? "fold-level-" : "launch-") + name.back();
    return name;
}
}

std::vector<UserShortcut> loadUserShortcuts()
{
    std::ifstream input(std::string(g_get_user_config_dir()) + "/revpad/shortcuts.ini");
    std::vector<UserShortcut> result;
    static const std::unordered_map<std::string, unsigned int> editorMessages{
#include "ShortcutMessages.inc"
    };
    KeyAliases aliases{
#include "VirtualKeys.inc"
    };
    std::vector<std::pair<std::string, std::string>> shortcuts;
    std::string section;
    for (std::string line; std::getline(input, line);)
    {
        if (line.starts_with("\xef\xbb\xbf")) line.erase(0, 3);
        line = clean(line);
        if (line.empty() || line.front() == '#' || line.front() == ';') continue;
        if (line.front() == '[')
        {
            section = uppercase(line);
            continue;
        }
        auto equals = line.find('=');
        if (equals == line.npos) continue;
        auto name = clean(line.substr(0, equals));
        auto value = clean(line.substr(equals + 1));
        if (section == "[VIRTKEYS]") aliases[uppercase(name)] = hexNumber(value);
        else if (section == "[SHORTCUTS]") shortcuts.emplace_back(name, value);
    }
    for (const auto& [name, value] : shortcuts)
    {
        std::istringstream fields(value);
        std::string mods, first, second, extra;
        if (!std::getline(fields, mods, ',') || !std::getline(fields, first, ',')) continue;
        std::getline(fields, second, ',');
        if (std::getline(fields, extra, ',')) continue;
        guint mask = 0;
        bool valid = true;
        std::istringstream modifiers(mods);
        for (std::string mod; std::getline(modifiers, mod, '|');)
        {
            mod = clean(mod);
            if (!g_ascii_strcasecmp(mod.c_str(), "ctrl")) mask |= GDK_CONTROL_MASK;
            else if (!g_ascii_strcasecmp(mod.c_str(), "alt")) mask |= GDK_MOD1_MASK;
            else if (!g_ascii_strcasecmp(mod.c_str(), "shift")) mask |= GDK_SHIFT_MASK;
            else valid = false;
        }
        auto key = keyValue(clean(first), aliases);
        second = clean(second);
        auto next = keyValue(second, aliases);
        if (valid && key && (second.empty() || next))
        {
            auto message = editorMessages.find(name);
            result.push_back({key, next, mask, actionName(name), message == editorMessages.end() ? 0 : message->second});
        }
    }
    return result;
}
