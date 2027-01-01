// core/sys.hpp -- the operating system's small services, one interface: the standard streams and the console, the local
// time, the machine's memory and cores, the text of an OS error code. Windows and POSIX implementations (sys_win.cpp,
// sys_posix.cpp). Processes are core/process.hpp, files fs.hpp, locks file_lock.hpp, libraries dynlib.hpp, sockets
// socket.hpp.
#pragma once

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cb::sys {

// Whether this is Windows: for a choice that is not a call to the system (a line's end, a script's language). Both sides are compiled
// everywhere, so neither can rot; what does call the system is a function of this layer.
#ifdef _WIN32
inline constexpr bool kWindows = true;
#else
inline constexpr bool kWindows = false;
#endif

enum class Stream { In, Out, Err };

// Put the console in UTF-8 for input and output (Windows: code page 65001; elsewhere it already is). Called once at startup.
void use_utf8_console();
// Whether our standard stream is a terminal (an interactive console) and not a file or a pipe.
bool is_terminal(Stream which);
// Write bytes to our standard output or error, unbuffered, to whatever the stream is now (a test may have redirected it);
// false if they could not all be written.
bool write_stream(Stream which, std::string_view data);

// Redirect our standard output or error to a file (truncated) for the life of the object, for the C and C++ libraries'
// writers and for children that inherit the stream; the stream is restored afterwards.
class StreamRedirect {
public:
    StreamRedirect(Stream which, const std::filesystem::path& file);
    StreamRedirect(StreamRedirect&&) noexcept;
    StreamRedirect(const StreamRedirect&) = delete;
    StreamRedirect& operator=(const StreamRedirect&) = delete;
    StreamRedirect& operator=(StreamRedirect&&) = delete;
    ~StreamRedirect();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Standard output kept for one writer: from take_stdout() on, what anything else prints goes to stderr, and only write() reaches
// the pipe or file that was standard output (bytes, unbuffered).
class PrivateStdout {
public:
    explicit PrivateStdout(int file) : file_(file) {}
    PrivateStdout(const PrivateStdout&) = delete;
    PrivateStdout& operator=(const PrivateStdout&) = delete;
    void write(std::string_view bytes) const;

private:
    int file_;
};
std::shared_ptr<PrivateStdout> take_stdout();

struct LocalTime {
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0, millisecond = 0;
};
// The wall clock now, in the machine's time zone.
LocalTime local_time();

// Memory the machine can give new work now, in GiB (physical, and what the paging limit leaves); -1 if unknown.
double available_memory_gb();
// The memory this process has taken, in bytes (Windows: committed; Linux: resident); nullopt if the system does not say.
std::optional<std::uint64_t> process_memory_bytes();
// Lower this process's scheduling priority (background work); false if the system refused.
bool lower_priority();
// Restrict this process to the first `cores` processors; false if the system refused or does not allow it.
bool limit_cores(int cores);
// Physical memory installed, in GiB.
std::optional<double> total_memory_gb();
// The system's processor time since boot, in one unit: the part spent idle and the whole (an interval's idle share is the
// difference of two samples); false if the system will not say.
bool cpu_times(std::uint64_t& idle, std::uint64_t& total);
// End this process as an access violation does (Windows: exit code 0xC0000005; elsewhere: SIGSEGV), for a test of what a
// crashed worker leaves; nothing is written or cleaned up.
[[noreturn]] void die_of_access_violation();
// Lower the calling thread's priority only (a worker of a pool), not the process's.
void lower_thread_priority();
// A time of the clock as the machine's time zone writes it (localtime_s / localtime_r).
std::tm local_tm(std::time_t when);
// The same, saying when the time cannot be written; and in UTC.
std::optional<std::tm> try_local_tm(std::time_t when);
std::optional<std::tm> try_utc_tm(std::time_t when);

// The names of this process's environment variables (Windows' "=C:" entries left out).
std::vector<std::string> environment_names();
// The file of the program or library that holds the code at `address`; empty if the system does not know.
std::filesystem::path module_file(const void* address);
// The function the running program itself (not a library of it) exports under this name; null: none.
void* own_export(const char* name);
// Whether a folder is on a disk that is carried around: a USB stick, a memory card (Windows; elsewhere always false).
bool is_removable(const std::filesystem::path& folder);
// The user's desktop, where it really is (it may have been moved, into OneDrive's folder for one); empty when there is none.
std::filesystem::path desktop();
// Text for a C interface that takes wchar_t: UTF-16 on Windows, UTF-32 elsewhere.
std::wstring to_wide(std::string_view utf8);
std::string from_wide(std::wstring_view wide);

// The language of the user interface ("en-US"); empty if the system does not say.
std::string ui_language();
// The operating system: `name` is "windows", "linux", "osx" or empty; `machine` is the processor's name ("x86_64", "arm64", "x86" ...).
struct OsVersion {
    std::string name, version, machine;
};
OsVersion os_version();
// Makes (or empties) a file for writing bytes; nullptr if it cannot be made (errno says why).
std::FILE* create_file(const std::filesystem::path& file);
// Runs `work` on a thread of its own with a stack of `bytes`, which are reserved and used only as needed, and waits for it; an
// exception it throws is thrown here. When there is no thread to be had, `work` runs on the caller's stack.
void run_with_stack(std::size_t bytes, const std::function<void()>& work);

// The text of an operating-system error code, without a trailing newline (Windows: GetLastError codes; elsewhere: errno).
std::string error_message(std::int64_t code);
// The calling thread's last operating-system error code (GetLastError; errno).
std::int64_t last_error();

}  // namespace cb::sys
