// cb-unity: alone
// The POSIX implementation of core/sys.hpp.
#ifndef _WIN32

#include <dlfcn.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <sched.h>
#include <sys/utsname.h>
#include <sys/resource.h>
#include <sys/sysinfo.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <exception>
#include <functional>
#include <thread>

#include "core/sys.hpp"

#include "core/env.hpp"
#include "core/fs.hpp"

namespace cb::sys {

namespace {

int fd_of(Stream which) {
    switch (which) {
        case Stream::In: return STDIN_FILENO;
        case Stream::Out: return STDOUT_FILENO;
        case Stream::Err: return STDERR_FILENO;
    }
    return STDOUT_FILENO;
}

}  // namespace

void use_utf8_console() {}

bool is_terminal(Stream which) { return ::isatty(fd_of(which)) != 0; }

bool write_stream(Stream which, std::string_view data) {
    while (!data.empty()) {
        const ssize_t wrote = ::write(fd_of(which), data.data(), data.size());
        if (wrote < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (wrote == 0) return false;
        data.remove_prefix(static_cast<std::size_t>(wrote));
    }
    return true;
}

struct StreamRedirect::Impl {
    int fd = -1, saved = -1;
};

StreamRedirect::StreamRedirect(Stream which, const std::filesystem::path& path) : impl_(std::make_unique<Impl>()) {
    impl_->fd = fd_of(which);
    impl_->saved = ::fcntl(impl_->fd, F_DUPFD_CLOEXEC, 3);
    const int file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (file >= 0) {
        ::dup2(file, impl_->fd);
        ::close(file);
    }
}

StreamRedirect::StreamRedirect(StreamRedirect&&) noexcept = default;

StreamRedirect::~StreamRedirect() {
    if (!impl_ || impl_->saved < 0) return;
    ::dup2(impl_->saved, impl_->fd);
    ::close(impl_->saved);
}

LocalTime local_time() {
    timespec ts{};
    ::clock_gettime(CLOCK_REALTIME, &ts);
    tm parts{};
    const time_t seconds = ts.tv_sec;
    ::localtime_r(&seconds, &parts);
    return {parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday, parts.tm_hour, parts.tm_min, parts.tm_sec,
            static_cast<int>(ts.tv_nsec / 1'000'000)};
}

double available_memory_gb() {
    // The available figure of /proc/meminfo counts what the page cache would give back; the free figure alone does not.
    std::ifstream meminfo("/proc/meminfo");
    std::string key;
    while (meminfo >> key) {
        if (key == "MemAvailable:") {
            double kib = 0;
            meminfo >> kib;
            return kib / (1024.0 * 1024.0);
        }
        meminfo.ignore(4096, '\n');
    }
    struct sysinfo info{};
    if (::sysinfo(&info) != 0) return -1.0;
    return static_cast<double>(info.freeram) * info.mem_unit / static_cast<double>(1ull << 30);
}

bool lower_priority() {
    errno = 0;
    const int r = ::nice(10);
    return !(r == -1 && errno != 0);
}

bool limit_cores(int cores) {
    cpu_set_t set;
    CPU_ZERO(&set);
    const int available = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
    for (int i = 0; i < std::min(cores, available); ++i) CPU_SET(i, &set);
    return ::sched_setaffinity(0, sizeof set, &set) == 0;
}

std::optional<double> total_memory_gb() {
    struct sysinfo info{};
    if (::sysinfo(&info) != 0) return std::nullopt;
    return static_cast<double>(info.totalram) * info.mem_unit / static_cast<double>(1ull << 30);
}

bool cpu_times(std::uint64_t& idle, std::uint64_t& total) {
    std::ifstream stat("/proc/stat");
    std::string label;
    if (!(stat >> label) || label != "cpu") return false;
    std::uint64_t user = 0, nice = 0, system = 0, idle_ticks = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
    stat >> user >> nice >> system >> idle_ticks >> iowait >> irq >> softirq >> steal;
    idle = idle_ticks + iowait;
    total = user + nice + system + idle_ticks + iowait + irq + softirq + steal;
    return true;
}

void die_of_access_violation() {
    std::signal(SIGSEGV, SIG_DFL);
    std::raise(SIGSEGV);
    std::abort();   // (not reached, unless the signal is blocked)
}

void lower_thread_priority() {
    // (on Linux nice is per thread: setpriority on the calling thread's id)
    ::setpriority(PRIO_PROCESS, static_cast<id_t>(::syscall(SYS_gettid)), 10);
}

std::tm local_tm(std::time_t when) {
    std::tm out{};
    ::localtime_r(&when, &out);
    return out;
}

std::optional<std::tm> try_local_tm(std::time_t when) {
    std::tm out{};
    if (localtime_r(&when, &out) == nullptr) return std::nullopt;
    return out;
}

std::optional<std::tm> try_utc_tm(std::time_t when) {
    std::tm out{};
    if (gmtime_r(&when, &out) == nullptr) return std::nullopt;
    return out;
}

std::optional<std::uint64_t> process_memory_bytes() {
    // Linux: the resident set from /proc/self/statm (pages); elsewhere the system does not say.
    std::ifstream statm("/proc/self/statm");
    std::uint64_t size_pages = 0, resident_pages = 0;
    if (!(statm >> size_pages >> resident_pages)) return std::nullopt;
    return resident_pages * static_cast<std::uint64_t>(::sysconf(_SC_PAGESIZE));
}

std::vector<std::string> environment_names() {
    std::vector<std::string> names;
    for (char** e = environ; e && *e; ++e) {
        const std::string_view entry(*e);
        const std::size_t eq = entry.find('=', 1);   // (the drive-current-directory variables begin with '=')
        if (eq != std::string_view::npos && !entry.starts_with('=')) names.emplace_back(entry.substr(0, eq));
    }
    return names;
}

bool is_removable(const std::filesystem::path&) { return false; }

std::filesystem::path desktop() {
    const auto home = env::path("HOME");
    if (!home) return {};
    std::filesystem::path found = *home / "Desktop";
    // (its name in the user's language: XDG_DESKTOP_DIR="$HOME/Schreibtisch" in user-dirs.dirs)
    std::ifstream names(env::path("XDG_CONFIG_HOME").value_or(*home / ".config") / "user-dirs.dirs");
    constexpr std::string_view key = "XDG_DESKTOP_DIR=\"", start = "$HOME";
    for (std::string line; std::getline(names, line);) {
        if (!line.starts_with(key) || !line.ends_with('"') || line.size() <= key.size()) continue;
        const std::string said = line.substr(key.size(), line.size() - key.size() - 1);
        found = said.starts_with(start) ? std::filesystem::path(home->string() + said.substr(start.size())) : std::filesystem::path(said);
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(found, ec) || std::filesystem::equivalent(found, *home, ec)) return {};   // (the home folder itself: no desktop)
    return found;
}

void* own_export(const char* name) {
    void* const program = ::dlopen(nullptr, RTLD_NOW);
    void* const found = program == nullptr ? nullptr : ::dlsym(program, name);
    // (the search goes on in the libraries the program is linked with: only its own counts)
    const std::filesystem::path file = found == nullptr ? std::filesystem::path() : module_file(found);
    if (program != nullptr) ::dlclose(program);
    return !file.empty() && file == fs::executable_path() ? found : nullptr;
}

std::filesystem::path module_file(const void* address) {
    Dl_info info{};
    link_map* module = nullptr;
    if (dladdr1(address, &info, reinterpret_cast<void**>(&module), RTLD_DL_LINKMAP) == 0 || info.dli_fname == nullptr) return {};
    // The program itself has no name in the list of modules, and dli_fname is then the word it was started with: "codebreaker", found on PATH.
    if (module != nullptr && (module->l_name == nullptr || *module->l_name == '\0')) return fs::executable_path();
    return std::filesystem::absolute(info.dli_fname);
}

std::wstring to_wide(std::string_view s) {
    std::wstring out;
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const int extra = c < 0x80 ? 0 : c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        char32_t cp = extra == 0 ? c : c & (0x3Fu >> extra);
        for (int k = 1; k <= extra && i + static_cast<std::size_t>(k) < s.size(); ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + static_cast<std::size_t>(k)]) & 0x3Fu);
        out.push_back(static_cast<wchar_t>(cp));
        i += static_cast<std::size_t>(extra) + 1;
    }
    return out;
}
std::string from_wide(std::wstring_view s) {
    std::string out;
    for (const wchar_t w : s) {
        const char32_t cp = static_cast<char32_t>(w);
        if (cp < 0x80) out.push_back(static_cast<char>(cp));
        else if (cp < 0x800) { out.push_back(static_cast<char>(0xC0 | (cp >> 6))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
        else if (cp < 0x10000) { out.push_back(static_cast<char>(0xE0 | (cp >> 12))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
        else { out.push_back(static_cast<char>(0xF0 | (cp >> 18))); out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F))); out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
    }
    return out;
}

std::shared_ptr<PrivateStdout> take_stdout() {
    std::fflush(stdout);
    const int file = ::dup(1);
    ::dup2(2, 1);
    return std::make_shared<PrivateStdout>(file);
}
void PrivateStdout::write(std::string_view bytes) const { [[maybe_unused]] const ssize_t written = ::write(file_, bytes.data(), bytes.size()); }

std::string ui_language() {
    std::string name = env::get("LANG").value_or("");   // "en_US.UTF-8"
    if (const std::size_t cut = name.find_first_of(".@"); cut != std::string::npos) name.resize(cut);
    for (char& c : name)
        if (c == '_') c = '-';
    return name == "C" || name == "POSIX" ? std::string() : name;
}

OsVersion os_version() {
    OsVersion os;
    struct utsname u {};
    if (::uname(&u) != 0) return os;
    const std::string_view system = u.sysname;
    os.name = system == "Darwin" ? "osx" : system == "Linux" ? "linux" : "";
    os.machine = u.machine;
    os.version = u.release;
    return os;
}

std::FILE* create_file(const std::filesystem::path& file) { return std::fopen(file.c_str(), "wb"); }

namespace {

struct StackRun {
    const std::function<void()>* work;
    std::exception_ptr error;
    static void* entry(void* self) {
        auto* run = static_cast<StackRun*>(self);
        try {
            (*run->work)();
        } catch (...) {
            run->error = std::current_exception();
        }
        return nullptr;
    }
};

}  // namespace

void run_with_stack(std::size_t bytes, const std::function<void()>& work) {
    StackRun run{&work, nullptr};
    pthread_attr_t attributes;
    pthread_t thread;
    if (::pthread_attr_init(&attributes) != 0) return work();
    const bool started = ::pthread_attr_setstacksize(&attributes, bytes) == 0 && ::pthread_create(&thread, &attributes, &StackRun::entry, &run) == 0;
    ::pthread_attr_destroy(&attributes);
    if (!started) return work();
    ::pthread_join(thread, nullptr);
    if (run.error) std::rethrow_exception(run.error);
}

std::string error_message(std::int64_t code) { return std::strerror(static_cast<int>(code)); }

std::int64_t last_error() { return errno; }

}  // namespace cb::sys

#endif  // !_WIN32
