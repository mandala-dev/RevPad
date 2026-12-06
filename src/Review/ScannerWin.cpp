#include "Scanner.h"
#include "ScannerPlatform.h"
#include "OutputCapture.h"
#include <windows.h>
#include <bcrypt.h>
#include <objbase.h>
#include <fstream>

std::wstring Wide(const std::string& s)
{
    if (s.empty())
        return {};
    int count = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring result(count, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), result.data(), count);
    return result;
}
namespace ReviewPlatform
{
using namespace std::string_literals;
fs::path temporaryDirectory()
{
    GUID id{};
    if (FAILED(CoCreateGuid(&id)))
        throw std::runtime_error("Cannot create review directory");
    wchar_t guid[40];
    StringFromGUID2(id, guid, 40);
    auto path = fs::temp_directory_path() / (L"RevPadReview-"s + guid);
    if (!fs::create_directory(path))
        throw std::runtime_error("Cannot create review directory");
    return path;
}
struct Handle
{
    HANDLE value;
    ~Handle()
    {
        if (value && value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
};
std::wstring quote(const fs::path& p)
{
    auto s = p.wstring();
    auto n = s.size();
    while (n && s[n - 1] == L'\\')
        --n;
    return L"\"" + s + std::wstring(s.size() - n, L'\\') + L"\"";
}
Result run(const fs::path& exe, const std::vector<fs::path>& arguments, const fs::path& cwd, const fs::path& log, const std::atomic_bool& stop, const OutputLine& combinedOutput)
{
    if (stop)
        throw std::runtime_error("Cancelled");
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    Handle              output{CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr)};
    Handle              nul{CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr)};
    if (output.value == INVALID_HANDLE_VALUE || nul.value == INVALID_HANDLE_VALUE)
        throw std::runtime_error("Cannot capture analyzer output");
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags    = STARTF_USESTDHANDLES;
    si.hStdOutput = output.value;
    si.hStdError  = combinedOutput ? output.value : nul.value;
    si.hStdInput  = nul.value;
    PROCESS_INFORMATION pi{};
    auto cmd = quote(exe);
    for (const auto& arg : arguments)
        cmd += L" " + quote(arg);
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | (combinedOutput ? CREATE_SUSPENDED : 0), nullptr, cwd.c_str(), &si, &pi))
        return {GetLastError(), {}};
    Handle process{pi.hProcess}, thread{pi.hThread};
    Handle job{nullptr};
    if (combinedOutput)
    {
        job.value = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (job.value && (!SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
                          !AssignProcessToJobObject(job.value, process.value)))
        {
            CloseHandle(job.value);
            job.value = nullptr;
        }
        ResumeThread(thread.value);
    }
    OutputCapture capture(log, combinedOutput);
    while (WaitForSingleObject(process.value, 60) == WAIT_TIMEOUT)
    {
        if (stop)
        {
            if (job.value) TerminateJobObject(job.value, 1);
            else TerminateProcess(process.value, 1);
            WaitForSingleObject(process.value, INFINITE);
            throw std::runtime_error("Cancelled");
        }
        capture.drain(false);
    }
    DWORD code = 1;
    GetExitCodeProcess(process.value, &code);
    CloseHandle(output.value);
    output.value = nullptr;
    if (combinedOutput) { capture.drain(true); return {code, {}}; }
    std::ifstream in(log, std::ios::binary);
    return {code, {std::istreambuf_iterator<char>(in), {}}};
}
std::string fingerprint(const std::string& signature)
{
    std::string digest(32, '\0');
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
           reinterpret_cast<PUCHAR>(const_cast<char*>(signature.data())), static_cast<ULONG>(signature.size()),
           reinterpret_cast<PUCHAR>(digest.data()), static_cast<ULONG>(digest.size())) < 0)
        throw std::runtime_error("Cannot fingerprint function");
    return digest;
}
fs::path gitExecutable()
{
    return findTool("git");
}
fs::path findTool(const std::string& name)
{
    wchar_t path[32768], env[32768];
    auto length = GetEnvironmentVariableW(L"PATH", env, 32768);
    if (!length || length >= 32768) return {};
    auto file = Wide(name) + L".exe";
    auto size = SearchPathW(env, file.c_str(), nullptr, 32768, path, nullptr);
    return size && size < 32768 ? fs::path(path) : fs::path();
}
bool skipDirectory(const fs::path& path) { return GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT; }
bool samePath(const fs::path& left, const fs::path& right) { return _wcsicmp(left.c_str(), right.c_str()) == 0; }
void makeWritable(const fs::path& path) { SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL); }
std::wstring displayPath(const fs::path& path) { return path.generic_wstring(); }
}
