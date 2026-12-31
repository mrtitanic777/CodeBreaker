// core/process.hpp -- running external programs (OpenWatcom, MASM, cmd) the one way.
//
// Everything goes through ProcessSpec: an argv (never a shell string), a working directory, environment
// overrides, what to do with stdin/stdout/stderr, a timeout and a priority. Output is *bytes*; the caller
// decodes it with the code page the tool speaks (cb::text::from_cp437 ...), once.
//
// Every child is started inside a Job Object that CodeBreaker creates with kill-on-close. A timeout, a
// kill(), the Process object's destruction and our own exit terminate exactly the processes in that job. No
// code in CodeBreaker walks process trees or kills by name or PID: the job is how children-of-children are
// cleaned up without it (the standing safety rule).
//
//     ProcessResult r = process::run({.argv = {"wasm", "-zq", src.string()}, .cwd = work,
//                                     .err = Capture::Merge, .timeout = std::chrono::minutes(5)});
//     std::string log = text::from_latin1(r.out);
//
// See docs/development/cpp-guide.md, section 10.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"

namespace cb::process {

// What to do with an output stream of the child.
struct Capture {
    enum Mode {
        Collect,   // gathered into ProcessResult::out / ::err (or read through Process::read)
        Inherit,   // the child writes to our own stdout/stderr
        Discard,   // thrown away
        Merge,     // stderr only: goes where stdout goes (so the two interleave in order)
        File,      // written to `file` (truncated, or added to when `append`)
    };
    Mode mode = Collect;
    std::filesystem::path file;
    bool append = false;   // File only: keep what the file holds and write after it

    Capture(Mode m = Collect) : mode(m) {}   // NOLINT: lets `.err = Capture::Merge` read naturally
    static Capture ToFile(std::filesystem::path p, bool append = false) {
        Capture c(File);
        c.file = std::move(p);
        c.append = append;
        return c;
    }
};

enum class Priority { Normal, BelowNormal };   // BelowNormal for background sweeps

struct ProcessSpec {
    std::vector<std::string> argv;                    // argv[0] is found through PATH (and PATHEXT) as given below
    std::string as_written;                           // stands behind argv as it is, not quoted: a whole command for a shell (cmd.exe's /c, sh's -c)
    std::optional<std::filesystem::path> cwd;         // default: ours
    std::map<std::string, std::string> env;           // overrides on top of the inherited environment
    std::vector<std::string> env_remove;              // variables to drop from the inherited environment
    Bytes stdin_data;                                 // empty: stdin is NUL
    Capture out = Capture::Collect;
    Capture err = Capture::Collect;                   // or Capture::Merge
    std::chrono::milliseconds timeout{0};             // 0 = none; on expiry the whole job is terminated
    Priority priority = Priority::Normal;
    std::uint64_t memory_limit = 0;                   // bytes for the whole job; 0 = none
    std::uint32_t process_limit = 0;                  // the most processes the whole job holds at once: one more is not started; 0 = none (Windows only)
    // An interactive child (a terminal program): it shares this program's terminal -- stdin as well as stdout and stderr (set
    // those to Inherit) -- and on POSIX stays in our own session and foreground group, so the terminal's keys and resize
    // signals reach it. Only run() takes it.
    bool terminal = false;
};

struct ProcessResult {
    std::uint32_t exit_code = 0;                      // as Windows gives it (unsigned 32-bit)
    Bytes out;
    Bytes err;
    bool timed_out = false;
    std::chrono::milliseconds elapsed{0};
    std::chrono::milliseconds cpu{0};                 // the CPU time of the program and what it started (Windows: its job's), 0 where unknown
    std::uint64_t peak_bytes = 0;                     // the most memory it and what it started held at once (elsewhere than Windows: the largest one of them), 0 where unknown
    bool ok() const { return exit_code == 0 && !timed_out; }
};

// A program this process runs itself instead of starting it: the hook answers for a spec it takes, and nullopt starts the
// program as ever. Hooks are added at startup (build/x86link runs wlink in-process, build/x86cc wcc and wcc386); run() asks
// them first, in the order added, so every caller of a tool one takes gets the in-process one without a change of its own.
using InProcess = std::function<std::optional<ProcessResult>(const ProcessSpec&)>;
void add_in_process(InProcess hook);
// The first hook's answer for `spec` (nullopt: no hook takes this program). run() calls it.
std::optional<ProcessResult> run_in_process(const ProcessSpec& spec);

// The arguments a program is started with: `argv`, and for java and javac a small heap to begin with (-Xms16m) unless argv sizes the heap
// itself. Java otherwise claims 1/64 of the computer's memory at once -- 2 GB of 128 -- and a few dozen of them at work use up what
// Windows can promise, so that they, or other programs, stop. The heap still grows as the program needs.
std::vector<std::string> as_started(std::vector<std::string> argv);

// A watcher of every run (the capture of a tool's cases, for whoever studies them): `before` may keep a note of a run (a null note: this
// run is not watched), `after` is handed that note and the result. Watchers are added at startup by the program that wants one; with none,
// run() does nothing of the kind. A watcher must not throw: watching never changes what the run does.
struct Watch {
    std::function<std::shared_ptr<void>(const ProcessSpec&)> before;
    std::function<void(const std::shared_ptr<void>& note, const ProcessSpec&, const ProcessResult&)> after;
};
void add_watch(Watch watch);
// The notes of the watchers for `spec`, and then their `after`s: what run() calls around a child.
std::vector<std::shared_ptr<void>> watch_before(const ProcessSpec& spec);
void watch_after(const std::vector<std::shared_ptr<void>>& notes, const ProcessSpec& spec, const ProcessResult& result);

// Run to completion. Throws ToolError only if the program cannot be started (not found, access denied).
// A program that runs and fails is a ProcessResult with a non-zero exit_code, not an exception: the caller
// decides what a failure means. Descendants still running when the program exits are terminated.
ProcessResult run(const ProcessSpec& spec);

// run(), but a non-zero exit code or a timeout is a ToolError (TimeoutError) carrying the captured output.
ProcessResult run_checked(const ProcessSpec& spec);

// A running child, for streaming (a worker process, an interactive tool). Output capture is by pipe: use
// Collect for the streams you want to read. The destructor terminates the job.
class Process {
public:
    enum class Stream { Out, Err };

    Process(Process&& other) noexcept;
    Process& operator=(Process&& other) noexcept;
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
    ~Process();

    // Read up to buf.size() bytes of the stream; blocks until some arrive. 0 means end of stream.
    std::size_t read(Stream which, ByteSpan buf);
    // Everything until end of stream.
    Bytes read_all(Stream which);
    // Write to the child's stdin (blocks until all is written); close it to signal end of input.
    void write(ByteView data);
    void close_stdin();
    // Wait for the child to exit; nullopt if `timeout` passes first. Returns the exit code.
    std::optional<std::uint32_t> wait(std::chrono::milliseconds timeout = std::chrono::milliseconds::max());
    bool running() const;
    // The operating system's id of the child.
    std::uint32_t pid() const;
    // Terminate the job (the child and everything it started).
    void kill();

    struct Impl;   // (implementation detail; public only so the launch code in process.cpp can name it)

private:
    friend Process start(const ProcessSpec&);
    explicit Process(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// Start a child with a pipe on stdin and on each stream set to Collect. Throws ToolError if it cannot start.
Process start(const ProcessSpec& spec);

// A child that outlives this program (the service a command starts): in no job and no kill-on-close, in a process group
// (Windows) or session (POSIX) of its own, stdin empty. Its output goes where `out` and `err` say (File, Discard or Merge).
// Dropping the object lets go of the child without touching it; exit_code() tells whether it has ended.
class Detached {
public:
    Detached(Detached&& other) noexcept;
    Detached& operator=(Detached&& other) noexcept;
    Detached(const Detached&) = delete;
    Detached& operator=(const Detached&) = delete;
    ~Detached();

    std::uint32_t pid() const;
    // Its exit code once it has ended, else nullopt.
    std::optional<std::uint32_t> exit_code();

    struct Impl;
    explicit Detached(std::unique_ptr<Impl> impl);

private:
    std::unique_ptr<Impl> impl_;
};

// Start `spec` detached (timeout, memory_limit and stdin_data do not apply). Throws ToolError if it cannot start.
Detached start_detached(const ProcessSpec& spec);

// One argument quoted by the Windows argv rules (CommandLineToArgvW / the MSVC CRT): backslashes before a
// quote are doubled, embedded quotes escaped, spaces and empty arguments wrapped in quotes.
std::string quote_arg(std::string_view arg);
// The whole command line for an argv.
std::string command_line(const std::vector<std::string>& argv);

}  // namespace cb::process
