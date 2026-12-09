#include "Preferences.h"
#include "Language.h"
#include <algorithm>

namespace
{
std::vector<std::string> readList(GKeyFile* config, const char* group, const char* key)
{
    gsize count = 0;
    auto** values = g_key_file_get_string_list(config, group, key, &count, nullptr);
    std::vector<std::string> entries;
    for (gsize i = 0; i < count; ++i)
        entries.emplace_back(values[i]);
    g_strfreev(values);
    return entries;
}

void writeList(GKeyFile* config, const char* group, const char* key, const std::vector<std::string>& values)
{
    std::vector<const char*> entries;
    for (const auto& value : values)
        entries.push_back(value.c_str());
    g_key_file_set_string_list(config, group, key, entries.data(), entries.size());
}

std::string bookmarkKey(GFile* file)
{
    char* uri = g_file_get_uri(file);
    char* key = g_compute_checksum_for_string(G_CHECKSUM_SHA256, uri, -1);
    std::string result(key);
    g_free(key);
    g_free(uri);
    return result;
}
std::string syntaxKey(GFile* file)
{
    gchar* basename = g_file_get_basename(file);
    std::string name = basename ? basename : "";
    g_free(basename);
    auto dot = name.find_last_of('.');
    if (dot == name.npos || dot + 1 == name.size() || !languageForFile(name).empty())
        return "file-" + bookmarkKey(file);
    auto ext = name.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](char c) { return g_ascii_tolower(c); });
    auto* hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, ext.c_str(), -1);
    auto result = std::string("extension-") + hash;
    g_free(hash);
    return result;
}

}

Preferences& Preferences::get()
{
    static Preferences prefs;
    return prefs;
}

Preferences::Preferences() : config(g_key_file_new()), path(std::string(g_get_user_config_dir()) + "/revpad/settings.ini")
{
    g_key_file_load_from_file(config, path.c_str(), G_KEY_FILE_KEEP_COMMENTS, nullptr);
    if (!g_key_file_has_key(config, "workspace", "last-folder", nullptr))
    {
        auto folders = readList(config, "recent", "folders");
        if (!folders.empty())
        {
            g_key_file_set_string(config, "workspace", "last-folder", folders.front().c_str());
            flush();
        }
    }
}

Preferences::~Preferences() { g_key_file_unref(config); }

void Preferences::flush() const
{
    gchar* directory = g_path_get_dirname(path.c_str());
    g_mkdir_with_parents(directory, 0700);
    g_free(directory);
    gsize length = 0;
    gchar* text = g_key_file_to_data(config, &length, nullptr);
    auto* file = g_file_new_for_path(path.c_str());
    GError* error = nullptr;
    if (!g_file_replace_contents(file, text, length, nullptr, FALSE, G_FILE_CREATE_PRIVATE, nullptr, nullptr, &error))
    {
        g_warning("Could not save RevPad preferences: %s", error->message);
        g_error_free(error);
    }
    g_object_unref(file);
    g_free(text);
}

GtkPageSetup* Preferences::pageSetup() const
{
    auto* setup = gtk_page_setup_new_from_key_file(config, "Page Setup", nullptr);
    return setup ? setup : gtk_page_setup_new();
}

void Preferences::setPageSetup(GtkPageSetup* setup)
{
    gtk_page_setup_to_key_file(setup, config, "Page Setup");
    flush();
}

EditorSession Preferences::session() const
{
    EditorSession result;
    auto* serialized = g_key_file_get_string(config, "session", "documents", nullptr);
    if (!serialized)
        return result;
    auto* record = g_variant_parse(G_VARIANT_TYPE("(ssa(sxxxiiiaxs))"), serialized, nullptr, nullptr, nullptr);
    bool legacy = record == nullptr;
    if (legacy)
        record = g_variant_parse(G_VARIANT_TYPE("(ssa(sxxx))"), serialized, nullptr, nullptr, nullptr);
    g_free(serialized);
    if (!record)
        return result;
    const char *active, *folder, *uri;
    GVariantIter* entries;
    g_variant_get(record, legacy ? "(&s&sa(sxxx))" : "(&s&sa(sxxxiiiaxs))", &active, &folder, &entries);
    result.active = active;
    result.folder = folder;
    gint64 anchor, caret, firstVisible;
    if (legacy)
    {
        while (g_variant_iter_next(entries, "(&sxxx)", &uri, &anchor, &caret, &firstVisible))
            result.files.push_back({uri, anchor, caret, firstVisible});
    }
    else
    {
        int mode, width, offset;
        const char* draftPath;
        GVariantIter* folds;
        while (g_variant_iter_next(entries, "(&sxxxiiiax&s)", &uri, &anchor, &caret, &firstVisible, &mode, &width, &offset, &folds, &draftPath))
        {
            SessionFile file{uri, anchor, caret, firstVisible, mode, width, offset};
            file.draftPath = draftPath;
            gint64 line;
            while (g_variant_iter_next(folds, "x", &line)) file.folds.push_back(line);
            g_variant_iter_free(folds);
            auto* undo = g_key_file_get_string(config, "session-undo", std::to_string(result.files.size()).c_str(), nullptr);
            if (undo) file.undoHistory = undo;
            g_free(undo);
            result.files.push_back(std::move(file));
        }
    }
    g_variant_iter_free(entries);
    g_variant_unref(record);
    return result;
}

void Preferences::setSession(const EditorSession& session)
{
    GVariantBuilder entries;
    g_variant_builder_init(&entries, G_VARIANT_TYPE("a(sxxxiiiaxs)"));
    g_key_file_remove_group(config, "session-undo", nullptr);
    for (size_t index = 0; index < session.files.size(); ++index)
    {
        const auto& file = session.files[index];
        if (!file.undoHistory.empty())
            g_key_file_set_string(config, "session-undo", std::to_string(index).c_str(), file.undoHistory.c_str());
        GVariantBuilder folds;
        g_variant_builder_init(&folds, G_VARIANT_TYPE("ax"));
        for (auto line : file.folds) g_variant_builder_add(&folds, "x", line);
        g_variant_builder_add(&entries, "(sxxxiiiaxs)", file.uri.c_str(), file.anchor, file.caret, file.firstVisible,
                              file.selectionMode, file.scrollWidth, file.xOffset, &folds, file.draftPath.c_str());
    }
    auto* record = g_variant_ref_sink(g_variant_new("(ssa(sxxxiiiaxs))", session.active.c_str(), session.folder.c_str(), &entries));
    auto* serialized = g_variant_print(record, FALSE);
    g_key_file_set_string(config, "session", "documents", serialized);
    g_free(serialized);
    g_variant_unref(record);
    flush();
}

std::string Preferences::excludedSearchFolders() const
{
    auto* value = g_key_file_get_string(config, "searchreplace", "excludedfolders", nullptr);
    std::string result = value ? value : ".git;.svn";
    g_free(value);
    return result;
}

void Preferences::setExcludedSearchFolders(const std::string& folders)
{
    if (folders == excludedSearchFolders()) return;
    g_key_file_set_string(config, "searchreplace", "excludedfolders", folders.c_str());
    flush();
}

std::string Preferences::spellLanguage() const
{
    auto* value = g_key_file_get_string(config, "editor", "spell-language", nullptr);
    std::string result = value ? value : "";
    g_free(value);
    return result;
}

void Preferences::setSpellLanguage(const char* language)
{
    g_key_file_set_string(config, "editor", "spell-language", language);
    flush();
}

std::string Preferences::font() const
{
    auto* value = g_key_file_get_string(config, "editor", "font", nullptr);
    std::string result = value ? value : "Monospace 10";
    g_free(value);
    return result;
}

void Preferences::setFont(const char* description)
{
    g_key_file_set_string(config, "editor", "font", description);
    flush();
}

bool Preferences::flag(const char* key, bool fallback) const
{
    GError* error = nullptr;
    auto value = g_key_file_get_boolean(config, "editor", key, &error);
    if (!error)
        return value;
    g_error_free(error);
    return fallback;
}

int Preferences::number(const char* key, int fallback) const
{
    GError* error = nullptr;
    auto value = g_key_file_get_integer(config, "editor", key, &error);
    if (!error)
        return value;
    g_error_free(error);
    return fallback;
}

void Preferences::setFlag(const char* key, bool value)
{
    g_key_file_set_boolean(config, "editor", key, value);
    flush();
}

void Preferences::setNumber(const char* key, int value)
{
    g_key_file_set_integer(config, "editor", key, value);
    flush();
}

std::vector<std::string> Preferences::history(const char* group, const char* key) const
{
    return readList(config, group, key);
}

void Preferences::rememberHistory(const char* group, const char* key, const std::string& value)
{
    auto values = history(group, key);
    if (!values.empty() && values.front() == value) return;
    std::erase(values, value);
    values.insert(values.begin(), value);
    if (values.size() > 20) values.resize(20);
    writeList(config, group, key, values);
    flush();
}

LaunchCommands Preferences::launchCommands() const
{
    LaunchCommands result;
    for (size_t i = 0; i < result.size(); ++i)
    {
        auto values = readList(config, "launch", std::to_string(i).c_str());
        if (values.size() == 2)
            result[i] = {values[0], values[1]};
    }
    return result;
}

void Preferences::setLaunchCommands(const LaunchCommands& commands)
{
    for (size_t i = 0; i < commands.size(); ++i)
        writeList(config, "launch", std::to_string(i).c_str(), {commands[i].label, commands[i].command});
    flush();
}

bool Preferences::pinned(const char* kind, const std::string& uri) const
{
    auto pins = readList(config, "pinned", kind);
    return std::find(pins.begin(), pins.end(), uri) != pins.end();
}

void Preferences::setPinned(const char* kind, const std::string& uri, bool pin)
{
    auto pins = readList(config, "pinned", kind);
    std::erase(pins, uri);
    if (pin)
        pins.push_back(uri);
    writeList(config, "pinned", kind, pins);
    flush();
}

void Preferences::forgetRecent(const char* kind, const std::string& uri)
{
    for (auto group : {"recent", "pinned"})
    {
        auto entries = readList(config, group, kind);
        std::erase(entries, uri);
        writeList(config, group, kind, entries);
    }
    flush();
}

void Preferences::clearRecent(const char* kind)
{
    g_key_file_remove_key(config, "recent", kind, nullptr);
    g_key_file_remove_key(config, "pinned", kind, nullptr);
    flush();
}

std::vector<RecentItem<std::string>> Preferences::recentItems(bool foldersOnly) const
{
    std::vector<RecentItem<std::string>> entries;
    for (auto kind : {"folders", "files"})
    {
        const bool folder = g_str_equal(kind, "folders");
        if (foldersOnly && !folder) continue;
        auto pins = readList(config, "pinned", kind);
        for (auto& uri : readList(config, "recent", kind))
        {
            bool pinned = std::find(pins.begin(), pins.end(), uri) != pins.end();
            entries.push_back({std::move(uri), pinned, folder});
        }
    }
    groupRecentItems(entries);
    return entries;
}

std::vector<std::string> Preferences::workspaceFolders() const
{
    if (g_key_file_has_key(config, "workspace", "folders", nullptr))
        return readList(config, "workspace", "folders");
    auto last = lastFolder();
    return last.empty() ? std::vector<std::string>{} : std::vector<std::string>{last};
}

void Preferences::setWorkspaceFolders(const std::vector<std::string>& folders)
{
    writeList(config, "workspace", "folders", folders);
    flush();
}

std::string Preferences::lastFolder() const
{
    auto* value = g_key_file_get_string(config, "workspace", "last-folder", nullptr);
    std::string uri = value ? value : "";
    g_free(value);
    return uri;
}

void Preferences::remember(const char* kind, GFile* file)
{
    auto values = readList(config, "recent", kind);
    gchar* uri = g_file_get_uri(file);
    bool changedFolder = g_str_equal(kind, "folders") && lastFolder() != uri;
    if (changedFolder)
        g_key_file_set_string(config, "workspace", "last-folder", uri);
    if (!values.empty() && values.front() == uri)
    {
        if (changedFolder) flush();
        g_free(uri);
        return;
    }
    std::erase(values, uri);
    values.insert(values.begin(), uri);
    g_free(uri);
    if (values.size() > 25)
    {
        auto oldest = std::find_if(values.rbegin(), values.rend(), [&](const auto& entry) { return !pinned(kind, entry); });
        if (oldest != values.rend())
            values.erase(std::next(oldest).base());
    }
    writeList(config, "recent", kind, values);
    flush();
}

std::optional<std::string> Preferences::syntaxLanguage(GFile* file) const
{
    auto* value = g_key_file_get_string(config, "syntax", syntaxKey(file).c_str(), nullptr);
    if (!value) return std::nullopt;
    std::string language(value);
    g_free(value);
    return language;
}

void Preferences::setSyntaxLanguage(GFile* file, std::optional<std::string_view> language)
{
    auto key = syntaxKey(file);
    if (language)
        g_key_file_set_string(config, "syntax", key.c_str(), std::string(*language).c_str());
    else
        g_key_file_remove_key(config, "syntax", key.c_str(), nullptr);
    flush();
}

std::vector<int> Preferences::bookmarks(GFile* file) const
{
    auto key = bookmarkKey(file);
    gsize count = 0;
    auto* entries = g_key_file_get_integer_list(config, "bookmarks", key.c_str(), &count, nullptr);
    std::vector<int> lines;
    if (count)
        lines.assign(entries, entries + count);
    g_free(entries);
    return lines;
}

void Preferences::setBookmarks(GFile* file, const std::vector<int>& lines)
{
    if (lines == bookmarks(file))
        return;
    auto key = bookmarkKey(file);
    if (lines.empty())
        g_key_file_remove_key(config, "bookmarks", key.c_str(), nullptr);
    else
        g_key_file_set_integer_list(config, "bookmarks", key.c_str(), const_cast<gint*>(lines.data()), lines.size());
    flush();
}
