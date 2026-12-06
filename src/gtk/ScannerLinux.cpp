#include "../Review/Scanner.h"
#include "../Review/ScannerPlatform.h"
#include "../Review/OutputCapture.h"
#include <gio/gio.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <unistd.h>
#include <fstream>

std::wstring Wide(const std::string& utf8)
{
    static_assert(sizeof(wchar_t) == sizeof(gunichar));
    glong count = 0;
    auto* safe = g_utf8_make_valid(utf8.data(), utf8.size());
    auto* chars = g_utf8_to_ucs4_fast(safe, -1, &count);
    std::wstring result(chars, chars + count);
    g_free(chars);
    g_free(safe);
    return result;
}

namespace ReviewPlatform
{
fs::path temporaryDirectory()
{
    auto* path = g_dir_make_tmp("RevPadReview-XXXXXX", nullptr);
    if (!path)
        throw std::runtime_error("Cannot create review directory");
    fs::path result(path);
    g_free(path);
    return result;
}

fs::path gitExecutable()
{
    return findTool("git");
}

fs::path findTool(const std::string& name)
{
    auto* path = g_find_program_in_path(name.c_str());
    fs::path result(path ? path : "");
    g_free(path);
    return result;
}

Result run(const fs::path& exe, const std::vector<fs::path>& arguments, const fs::path& cwd,
           const fs::path& log, const std::atomic_bool& stop, const OutputLine& combinedOutput)
{
    if (stop)
        throw std::runtime_error("Cancelled");
    auto* launcher = g_subprocess_launcher_new(combinedOutput ? G_SUBPROCESS_FLAGS_STDERR_MERGE : G_SUBPROCESS_FLAGS_STDERR_SILENCE);
    if (combinedOutput)
        g_subprocess_launcher_set_child_setup(launcher, +[](gpointer) { setpgid(0, 0); }, nullptr, nullptr);
    g_subprocess_launcher_set_cwd(launcher, cwd.c_str());
    // Open and truncate before spawning: a live reader must never see the previous command's log.
    int fd = g_open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
    {
        g_object_unref(launcher);
        throw std::runtime_error("Cannot open command output");
    }
    g_subprocess_launcher_take_stdout_fd(launcher, fd);
    std::vector<const char*> args{exe.c_str()};
    for (const auto& arg : arguments)
        args.push_back(arg.c_str());
    args.push_back(nullptr);
    GError* error = nullptr;
    auto* process = g_subprocess_launcher_spawnv(launcher, args.data(), &error);
    g_object_unref(launcher);
    if (!process)
    {
        std::runtime_error exception(error->message);
        g_error_free(error);
        throw exception;
    }
    auto* context = g_main_context_new();
    g_main_context_push_thread_default(context);
    bool done = false;
    g_subprocess_wait_async(process, nullptr, +[](GObject* object, GAsyncResult* result, gpointer data) {
        g_subprocess_wait_finish(G_SUBPROCESS(object), result, nullptr);
        *static_cast<bool*>(data) = true;
    }, &done);
    auto* tick = g_timeout_source_new(60);
    g_source_set_callback(tick, +[](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr, nullptr);
    g_source_attach(tick, context);
    OutputCapture capture(log, combinedOutput);
    const char* id = g_subprocess_get_identifier(process);
    pid_t group = combinedOutput && id ? static_cast<pid_t>(g_ascii_strtoll(id, nullptr, 10)) : 0;
    while (!done)
    {
        if (stop)
        {
            if (group > 0) kill(-group, SIGKILL);
            g_subprocess_force_exit(process);
        }
        else capture.drain(false);
        g_main_context_iteration(context, TRUE);
    }
    g_source_destroy(tick);
    g_source_unref(tick);
    g_main_context_pop_thread_default(context);
    g_main_context_unref(context);
    unsigned long code = g_subprocess_get_if_exited(process) ? g_subprocess_get_exit_status(process) : 1;
    g_object_unref(process);
    if (stop)
        throw std::runtime_error("Cancelled");
    if (combinedOutput) { capture.drain(true); return {code, {}}; }
    std::ifstream in(log, std::ios::binary);
    return {code, {std::istreambuf_iterator<char>(in), {}}};
}

bool skipDirectory(const fs::path& path) { return fs::is_symlink(path); }
bool samePath(const fs::path& left, const fs::path& right) { return left == right; }
void makeWritable(const fs::path& path) { fs::permissions(path, fs::perms::owner_write, fs::perm_options::add); }
std::wstring displayPath(const fs::path& path) { return Wide(path.string()); }

std::string fingerprint(const std::string& value)
{
    auto* hex = g_compute_checksum_for_data(G_CHECKSUM_SHA256,
        reinterpret_cast<const guchar*>(value.data()), value.size());
    std::string result(hex);
    g_free(hex);
    return result;
}
}
