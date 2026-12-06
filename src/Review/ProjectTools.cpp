#include "ProjectTools.h"
#include "ScannerPlatform.h"
#include <algorithm>
#include <charconv>
#include <string_view>

namespace fs = std::filesystem;
using namespace ReviewPlatform;

namespace
{
struct Command
{
    std::string tool;
    std::vector<fs::path> args;
};

Spot location(std::string_view text, const fs::path& cwd, const fs::path& project, bool cargo)
{
    auto start = text.find_first_not_of(" \t");
    if (start == text.npos) return {};
    text.remove_prefix(start);
    auto node = text.find_first_not_of("0123456789");
    if (node != text.npos && text[node] == '>') text.remove_prefix(node + 1);
    for (std::string_view prefix : {"vet: ", "CMake Error at ", "CMake Warning at "})
        if (text.starts_with(prefix)) text.remove_prefix(prefix.size());
    // file:line[:column], or MSVC's file(line[,column]). Skip drive letters and
    // parentheses in filenames. Only real files become navigation targets.
    for (auto pos = text.find_first_of(":("); pos != text.npos; pos = text.find_first_of(":(", pos + 1))
    {
        int line = 0;
        const char* end = text.data() + text.size();
        auto parsed = std::from_chars(text.data() + pos + 1, end, line);
        if (parsed.ec != std::errc{} || line <= 0 || parsed.ptr == end) continue;
        if (text[pos] == '(')
        {
            auto ptr = parsed.ptr;
            if (*ptr == ',')
            {
                int column;
                auto col = std::from_chars(ptr + 1, end, column);
                if (col.ec != std::errc{}) continue;
                ptr = col.ptr;
            }
            if (ptr == end || *ptr != ')') continue;
        }
        else if (*parsed.ptr != ':' && *parsed.ptr != ' ') continue;
        auto name = fs::u8path(text.substr(0, pos));
        auto file = (cwd / name).lexically_normal();
        std::error_code ec;
        if (!fs::is_regular_file(file, ec)) file = (project / name).lexically_normal();
        // Cargo prints member paths relative to its workspace even when invoked in the member.
        if (cargo && !name.is_absolute() && !fs::is_regular_file(file, ec))
        {
            for (auto parent = project.parent_path(); parent != parent.root_path(); parent = parent.parent_path())
                if (fs::is_regular_file(parent / "Cargo.toml", ec) && fs::is_regular_file(parent / name, ec))
                {
                    file = parent / name;
                    break;
                }
        }
        if (!fs::is_regular_file(file, ec))
        {
            auto bracket = text.rfind(" [");
            if (bracket != text.npos && text.back() == ']')
                file = (project / fs::u8path(text.substr(bracket + 2, text.size() - bracket - 3))).parent_path() / name;
        }
        if (fs::is_regular_file(file, ec)) return {file.lexically_normal(), line, line, {}, true};
    }
    return {};
}

unsigned long execute(const Command& command, const fs::path& cwd, const fs::path& log,
                      const std::atomic_bool& stop, const Report& output, std::wstring& last)
{
    auto exe = ReviewPlatform::findTool(command.tool);
    if (exe.empty()) throw std::runtime_error(command.tool + " is required but was not found on PATH");
    fs::path base = command.tool == "cmake" && command.args.front() == "--build" ? command.args.at(1) : cwd;
    auto result = run(exe, command.args, cwd, log, stop, [&](const std::string& line) {
        // GNU Make reports working directory changes in recursive builds.
        auto enter = line.find("Entering directory '");
        auto leave = line.find("Leaving directory '");
        if (enter != line.npos && line.ends_with("'"))
            base = fs::u8path(line.substr(enter + 20, line.size() - enter - 21));
        else if (leave != line.npos && line.ends_with("'"))
            base = fs::u8path(line.substr(leave + 19, line.size() - leave - 20)).parent_path();
        auto spot = location(line, base, cwd, command.tool == "cargo");
        auto detail = Wide(line);
        if (!detail.empty()) last = detail;
        output({spot.file.empty() ? L"Output" : L"Diagnostic", std::move(detail), std::move(spot), {}});
    });
    return result.code;
}

bool cSource(const fs::path& p)
{
    auto e = p.extension();
    return e == ".c" || e == ".cc" || e == ".cpp" || e == ".cxx" || e == ".C";
}

std::vector<Command> buildCommands(const fs::path& dir, const fs::path& file)
{
    bool rust = file.extension() == ".rs" || file.filename() == "Cargo.toml";
    bool go = file.extension() == ".go" || file.filename() == "go.mod";
    bool cpp = cSource(file) || file.extension() == ".h" || file.extension() == ".hpp";
    if (!cpp && !go && fs::is_regular_file(dir / "Cargo.toml"))
        return {{"cargo", {"build", "--message-format=short", "--color=never"}}};
    if (!cpp && !rust && fs::is_regular_file(dir / "go.mod"))
        return {{"go", {"build", "./..."}}};
    if (rust || go) return {};
#ifdef _WIN32
    for (auto& entry : fs::directory_iterator(dir))
        if (entry.path().extension() == ".sln")
            return {{"MSBuild", {entry.path(), "/nologo", "/verbosity:minimal"}}};
#endif
    if (fs::is_regular_file(dir / "CMakeLists.txt"))
    {
        fs::path build = dir / "build";
        if (!fs::is_regular_file(build / "CMakeCache.txt") && fs::is_directory(build))
        {
            std::vector<fs::path> configured;
            for (auto& entry : fs::directory_iterator(build))
                if (fs::is_regular_file(entry.path() / "CMakeCache.txt")) configured.push_back(entry.path());
            if (configured.size() == 1) build = configured.front();
            if (configured.size() > 1) throw std::runtime_error("Multiple CMake builds: open the desired build directory.");
        }
        if (fs::is_regular_file(build / "CMakeCache.txt")) return {{"cmake", {"--build", build}}};
        return {{"cmake", {"-S", dir, "-B", build}}, {"cmake", {"--build", build}}};
    }
    if (fs::is_regular_file(dir / "CMakeCache.txt")) return {{"cmake", {"--build", dir}}};
    if (fs::is_regular_file(dir / "Makefile") || fs::is_regular_file(dir / "makefile"))
        return {{"make", {}}};
    return {};
}
}

fs::path ProjectFolderForFile(const fs::path& active)
{
    for (auto dir = active.parent_path(); !dir.empty(); dir = dir.parent_path())
    {
        if (!buildCommands(dir, active).empty()) return dir;
        if (dir == dir.root_path() || fs::exists(dir / ".git")) break;
    }
    return active.parent_path();
}

std::wstring BuildProject(const fs::path& workspace, const fs::path& active, const std::atomic_bool& stop,
                          const Report& output, const Status& status)
{
    auto root = fs::absolute(workspace).lexically_normal();
    if (!root.has_filename() && root.has_relative_path()) root = root.parent_path();
    auto dir = active.empty() ? root : active.parent_path();
    auto relative = dir.lexically_relative(root);
    if (!active.empty() && (relative.empty() || *relative.begin() == ".."))
    {
        if (fs::is_regular_file(root / "CMakeCache.txt")) dir = root;
        else root = ProjectFolderForFile(active);
    }
    const auto& file = active;
    if (fs::is_regular_file(root / "CMakeLists.txt") && cSource(file)) dir = root;
    std::vector<Command> commands;
    for (;; dir = dir.parent_path())
    {
        commands = buildCommands(dir, file);
        if (!commands.empty() || dir == root || dir == dir.parent_path()) break;
    }
    if (commands.empty() && !file.empty())
    {
        dir = file.parent_path();
        auto artifact = dir / "build" / file.stem();
#ifdef _WIN32
        artifact += ".exe";
#endif
        if (file.extension() == ".rs") commands.push_back({"rustc", {"--edition=2021", "--error-format=short", file, "-o", artifact}});
        else if (file.extension() == ".go") commands.push_back({"go", {"build", "-o", artifact, file}});
        else if (cSource(file))
        {
#ifdef _WIN32
            commands.push_back({"cl", {"/nologo", "/EHsc", file, fs::path("/Fe") += artifact}});
#else
            bool c = file.extension() == ".c";
            std::string compiler = c ? "cc" : "c++";
            if (findTool(compiler).empty()) compiler = c ? "clang" : "clang++";
            commands.push_back({compiler, {file, "-o", artifact}});
#endif
        }
        if (!commands.empty()) fs::create_directories(artifact.parent_path());
    }
    if (commands.empty()) return L"No supported build project here. Open a source file or project folder.";
    TempDirectory tmp;
    for (const auto& cmd : commands)
    {
        std::wstring description = Wide(cmd.tool);
        for (const auto& arg : cmd.args) description += L" " + displayPath(arg);
        status(description);
        output({L"Command", description, {}, {}});
        std::wstring last;
        auto code = execute(cmd, dir, tmp.path / "output", stop, output, last);
        if (code) return L"Build failed (exit " + std::to_wstring(code) + L")";
    }
    return L"Build succeeded";
}

std::wstring ReviewProject(const fs::path& directory, const fs::path& manifest, const fs::path& log,
                           const std::atomic_bool& stop, const Report& report)
{
    bool rust = manifest.filename() == "Cargo.toml";
    Command command = rust ? Command{"cargo", {"clippy", "--all-targets", "--message-format=short", "--color=never"}}
                           : Command{"go", {"vet", "./..."}};
    if (manifest.extension() == ".go")
        command.args = {"vet", manifest};
    else if (manifest.extension() == ".rs")
        command = {"rustc", {"--edition=2021", "--crate-type=lib", "--emit=metadata", "--error-format=short", "-o", log.parent_path() / "review.rmeta", manifest}};
    std::wstring last;
    auto code = execute(command, directory, log, stop, [&](Finding finding) {
        if (finding.first.file.empty()) return;
        finding.kind = rust ? L"Clippy" : command.tool == "rustc" ? L"rustc" : L"Go vet";
        report(std::move(finding));
    }, last);
    return code ? Wide(command.tool) + L" exited " + std::to_wstring(code) + L": " + last : L"";
}
