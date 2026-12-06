#pragma once
#include "Scanner.h"
#include <vector>

std::filesystem::path ProjectFolderForFile(const std::filesystem::path& active);

// The active file selects the project in a mixed-language workspace.
std::wstring BuildProject(const std::filesystem::path& workspace, const std::filesystem::path& active,
                          const std::atomic_bool& stop, const Report& output, const Status& status);

std::wstring ReviewProject(const std::filesystem::path& directory, const std::filesystem::path& manifest,
                           const std::filesystem::path& log, const std::atomic_bool& stop, const Report& report);
