#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace ReviewPlatform
{
namespace fs = std::filesystem;
struct Result { unsigned long code; std::string output; };
fs::path temporaryDirectory();
struct TempDirectory
{
    fs::path path = temporaryDirectory();
    ~TempDirectory()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};
fs::path gitExecutable();
fs::path findTool(const std::string& name);
using OutputLine = std::function<void(const std::string&)>;
Result run(const fs::path& exe, const std::vector<fs::path>& arguments, const fs::path& cwd,
           const fs::path& log, const std::atomic_bool& stop, const OutputLine& combinedOutput = {});
bool skipDirectory(const fs::path& path);
bool samePath(const fs::path& left, const fs::path& right);
void makeWritable(const fs::path& path);
std::string fingerprint(const std::string& value);
std::wstring displayPath(const fs::path& path);
}
