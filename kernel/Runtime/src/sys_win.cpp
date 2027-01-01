// The Windows implementation of core/sys.hpp.
#ifdef _WIN32

#include <windows.h>
#include <psapi.h>   // (after windows.h)

#include <fcntl.h>
#include <io.h>
#include <share.h>
#ifdef _MSC_VER
#pragma warning(disable : 4996)   // (_wsopen, _wfsopen: Windows XP's C runtime has none of the _s functions MSVC wants in their place)
#endif
#include <sys/stat.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <thread>

#include "core/sys.hpp"
#include "core/win.hpp"

namespace cb::sys {

namespace {

DWORD handle_id(Stream which) {
    switch (which) {
        case Stream::In: return STD_INPUT_HANDLE;
        case Stream::Out: return STD_OUTPUT_HANDLE;
        case Stream::Err: return STD_ERROR_HANDLE;
    }
    return STD_OUTPUT_HANDLE;
}

}  // namespace

void use_utf8_console() { win::use_utf8_console(); }

bool is_terminal(Stream which) {
    DWORD mode = 0;
    return GetConsoleMode(GetStdHandle(handle_id(which)), &mode) != 0;
}

bool write_stream(Stream which, std::string_view data) {
    HANDLE h = GetStdHandle(handle_id(which));
    if (h == INVALID_HANDLE_VALUE || h == nullptr) return false;
    while (!data.empty()) {
        DWORD wrote = 0;
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(data.size(), 1u << 20));
        if (!WriteFile(h, data.data(), chunk, &wrote, nullptr) || wrote == 0) return false;
        data.remove_prefix(wrote);
    }
    return true;
}

// The redirect is made on the C runtime's descriptor (_dup2 also points the process's standard handle at the file), so that
// the C and C++ libraries' writers, WriteFile on the handle and children that inherit it all reach the file.
struct StreamRedirect::Impl {
    int fd = -1, saved = -1;
    FILE* stream = nullptr;
};

StreamRedirect::StreamRedirect(Stream which, const std::filesystem::path& path) : impl_(std::make_unique<Impl>()) {
    impl_->fd = which == Stream::In ? 0 : which == Stream::Out ? 1 : 2;
    impl_->stream = which == Stream::In ? stdin : which == Stream::Out ? stdout : stderr;
    const int file = _wsopen(path.c_str(), _O_RDWR | _O_BINARY | _O_CREAT | _O_TRUNC, _SH_DENYNO, _S_IREAD | _S_IWRITE);
    if (file < 0) return;
    std::fflush(impl_->stream);
    impl_->saved = _dup(impl_->fd);
    _dup2(file, impl_->fd);
    _close(file);
}

StreamRedirect::StreamRedirect(StreamRedirect&&) noexcept = default;

StreamRedirect::~StreamRedirect() {
    if (!impl_ || impl_->saved < 0) return;
    std::fflush(impl_->stream);
    _dup2(impl_->saved, impl_->fd);
    _close(impl_->saved);
}

LocalTime local_time() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return {t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds};
}

double available_memory_gb() {
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof(m);
    if (!GlobalMemoryStatusEx(&m)) return -1.0;
    return static_cast<double>(std::min(m.ullAvailPhys, m.ullAvailPageFile)) / static_cast<double>(1ull << 30);
}

bool lower_priority() { return SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS) != 0; }

bool limit_cores(int cores) {
    const unsigned have = std::thread::hardware_concurrency();
    const int n = std::min<int>(cores, have == 0 ? 64 : static_cast<int>(have));
    const DWORD_PTR mask = n >= 64 ? ~DWORD_PTR{0} : (DWORD_PTR{1} << n) - 1;
    return SetProcessAffinityMask(GetCurrentProcess(), mask) != 0;
}

std::optional<double> total_memory_gb() {
    ULONGLONG kilobytes = 0;
    // (Windows XP does not say what is installed, only what it uses)
    static auto* const installed = win::find_function<BOOL WINAPI(ULONGLONG*)>(L"kernel32.dll", "GetPhysicallyInstalledSystemMemory");
    if (installed == nullptr || !installed(&kilobytes)) {
        MEMORYSTATUSEX memory{};
        memory.dwLength = sizeof memory;
        if (!GlobalMemoryStatusEx(&memory)) return std::nullopt;
        kilobytes = memory.ullTotalPhys / 1024;
    }
    return static_cast<double>(kilobytes) / (1024.0 * 1024.0);
}

bool cpu_times(std::uint64_t& idle, std::uint64_t& total) {
    FILETIME i{}, kernel{}, user{};
    if (!GetSystemTimes(&i, &kernel, &user)) return false;
    const auto value = [](const FILETIME& f) { return (static_cast<std::uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    idle = value(i);
    total = value(kernel) + value(user);   // (kernel time includes idle)
    return true;
}

void die_of_access_violation() {
    TerminateProcess(GetCurrentProcess(), 0xC0000005u);
    std::abort();   // (not reached: the call does not return for one's own process)
}

void lower_thread_priority() { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); }

std::tm local_tm(std::time_t when) {
    std::tm out{};
    localtime_s(&out, &when);
    return out;
}

std::optional<std::tm> try_local_tm(std::time_t when) {
    std::tm out{};
    if (localtime_s(&out, &when) != 0) return std::nullopt;
    return out;
}

std::optional<std::tm> try_utc_tm(std::time_t when) {
    std::tm out{};
    if (gmtime_s(&out, &when) != 0) return std::nullopt;
    return out;
}

std::optional<std::uint64_t> process_memory_bytes() {
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters))) return std::nullopt;
    return static_cast<std::uint64_t>(counters.PrivateUsage);
}

std::vector<std::string> environment_names() {
    std::vector<std::string> names;
    for (char** e = _environ; e && *e; ++e) {
        const std::string_view entry(*e);
        const std::size_t eq = entry.find('=', 1);   // (the drive-current-directory variables begin with '=')
        if (eq != std::string_view::npos && !entry.starts_with('=')) names.emplace_back(entry.substr(0, eq));
    }
    return names;
}

void* own_export(const char* name) { return reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(nullptr), name)); }

bool is_removable(const std::filesystem::path& folder) {
    std::error_code ec;
    return GetDriveTypeW(std::filesystem::absolute(folder, ec).root_path().c_str()) == DRIVE_REMOVABLE;
}

std::filesystem::path desktop() {
    // (shell32 is loaded when it is asked for: the programs that never ask, each worker among them, start without it)
    using Ask = HRESULT(WINAPI*)(HWND, int, HANDLE, DWORD, LPWSTR);
    const HMODULE shell = LoadLibraryW(L"shell32.dll");
    const auto ask = shell == nullptr ? nullptr : reinterpret_cast<Ask>(reinterpret_cast<void*>(GetProcAddress(shell, "SHGetFolderPathW")));
    constexpr int kDesktopFolder = 0x10;   // CSIDL_DESKTOPDIRECTORY
    wchar_t folder[MAX_PATH] = L"";
    std::error_code ec;
    if (ask == nullptr || ask(nullptr, kDesktopFolder, nullptr, 0, folder) != S_OK || !std::filesystem::is_directory(folder, ec)) return {};
    return folder;
}

std::filesystem::path module_file(const void* address) {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            static_cast<LPCWSTR>(address), &module))
        return {};
    std::wstring name(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(module, name.data(), static_cast<DWORD>(name.size()));
        if (n == 0) return {};
        if (n < name.size()) {
            name.resize(n);
            return std::filesystem::path(name);
        }
        name.resize(name.size() * 2);
    }
}

std::wstring to_wide(std::string_view utf8) { return win::to_wide(utf8); }
std::string from_wide(std::wstring_view wide) { return win::from_wide(wide); }

std::shared_ptr<PrivateStdout> take_stdout() {
    std::fflush(stdout);
    const int file = _dup(1);
    _dup2(2, 1);
    _setmode(file, _O_BINARY);
    return std::make_shared<PrivateStdout>(file);
}
void PrivateStdout::write(std::string_view bytes) const { _write(file_, bytes.data(), static_cast<unsigned>(bytes.size())); }

std::string ui_language() {
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
    const LCID locale = MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT);
    static auto* const locale_name = win::find_function<int WINAPI(LCID, LPWSTR, int, DWORD)>(L"kernel32.dll", "LCIDToLocaleName");
    if (locale_name != nullptr) return locale_name(locale, name, LOCALE_NAME_MAX_LENGTH, 0) > 0 ? win::from_wide(name) : std::string();
    // (Windows XP: the name is made from its two halves)
    wchar_t country[LOCALE_NAME_MAX_LENGTH] = {};
    if (GetLocaleInfoW(locale, LOCALE_SISO639LANGNAME, name, LOCALE_NAME_MAX_LENGTH) <= 0) return {};
    if (GetLocaleInfoW(locale, LOCALE_SISO3166CTRYNAME, country, LOCALE_NAME_MAX_LENGTH) <= 0) return win::from_wide(name);
    return win::from_wide(name) + "-" + win::from_wide(country);
}

OsVersion os_version() {
    OsVersion os;
    os.name = "windows";
#if defined(_M_ARM64) || defined(__aarch64__)
    os.machine = "arm64";
#elif defined(_M_ARM) || defined(__arm__)
    os.machine = "arm";
#elif defined(_M_IX86) || defined(__i386__)
    os.machine = "x86";
#else
    os.machine = "x86_64";
#endif
    // major.minor of the real version (RtlGetVersion: GetVersionEx lies to a program with no manifest)
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    os.version = "10.0";
    if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")))) {
            OSVERSIONINFOW info{};
            info.dwOSVersionInfoSize = sizeof(info);
            if (fn(&info) == 0) os.version = std::to_string(info.dwMajorVersion) + "." + std::to_string(info.dwMinorVersion);
        }
    }
    return os;
}

std::FILE* create_file(const std::filesystem::path& file) {
    return _wfsopen(file.c_str(), L"wb", _SH_DENYRW);   // (shared with no one, as _wfopen_s opens it)
}

namespace {

struct StackRun {
    const std::function<void()>* work;
    std::exception_ptr error;
    static DWORD WINAPI entry(LPVOID self) {
        auto* run = static_cast<StackRun*>(self);
        try {
            (*run->work)();
        } catch (...) {
            run->error = std::current_exception();
        }
        return 0;
    }
};

}  // namespace

void run_with_stack(std::size_t bytes, const std::function<void()>& work) {
    StackRun run{&work, nullptr};
    HANDLE thread = CreateThread(nullptr, bytes, &StackRun::entry, &run, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (thread == nullptr) return work();
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    if (run.error) std::rethrow_exception(run.error);
}

std::string error_message(std::int64_t code) { return win::error_message(static_cast<std::uint32_t>(code)); }

std::int64_t last_error() { return GetLastError(); }

}  // namespace cb::sys

#endif  // _WIN32
