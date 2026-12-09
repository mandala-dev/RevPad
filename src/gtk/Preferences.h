#pragma once

#include <gtk/gtk.h>
#include "../RecentItems.h"
#include <array>
#include <optional>
#include <string_view>
#include <string>
#include <vector>

struct SessionFile
{
    std::string uri;
    gint64 anchor, caret, firstVisible;
    int selectionMode = 0, scrollWidth = 0, xOffset = 0;
    std::vector<gint64> folds;
    std::string draftPath, undoHistory;
};

struct EditorSession
{
    std::vector<SessionFile> files;
    std::string active, folder;
};

struct LaunchCommand { std::string label, command; };
using LaunchCommands = std::array<LaunchCommand, 10>;

class Preferences
{
public:
    static Preferences& get();
    std::vector<std::string> history(const char* group, const char* key) const;
    void rememberHistory(const char* group, const char* key, const std::string& value);
    LaunchCommands launchCommands() const;
    void setLaunchCommands(const LaunchCommands& commands);
    GtkPageSetup* pageSetup() const;
    void setPageSetup(GtkPageSetup* setup);
    EditorSession session() const;
    void setSession(const EditorSession& session);
    std::string excludedSearchFolders() const;
    void setExcludedSearchFolders(const std::string& folders);
    std::string spellLanguage() const;
    void setSpellLanguage(const char* language);
    std::string font() const;
    void setFont(const char* description);
    bool flag(const char* key, bool fallback) const;
    int number(const char* key, int fallback) const;
    void setFlag(const char* key, bool value);
    void setNumber(const char* key, int value);
    std::vector<RecentItem<std::string>> recentItems(bool foldersOnly = false) const;
    std::vector<std::string> workspaceFolders() const;
    void setWorkspaceFolders(const std::vector<std::string>& folders);
    std::string lastFolder() const;
    bool pinned(const char* kind, const std::string& uri) const;
    void setPinned(const char* kind, const std::string& uri, bool pin);
    void forgetRecent(const char* kind, const std::string& uri);
    void clearRecent(const char* kind);
    void remember(const char* kind, GFile* file);
    std::optional<std::string> syntaxLanguage(GFile* file) const;
    void setSyntaxLanguage(GFile* file, std::optional<std::string_view> language);
    std::vector<int> bookmarks(GFile* file) const;
    void setBookmarks(GFile* file, const std::vector<int>& lines);

private:
    Preferences();
    ~Preferences();
    void flush() const;
    GKeyFile* config;
    std::string path;
};
