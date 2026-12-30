// app/Posix/crash_report.cpp -- see crash_report.hpp.
// cb-unity: alone
#include "app/crash_report.hpp"

#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <ucontext.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

namespace cb::app {

namespace {

// The report is the Windows one, its exception numbers included: what a crash was reads the same on every system. It is written with
// write(2) from a stack of its own, because the thread's may be what ran out.
constexpr int kSignals[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL};
alignas(16) char g_stack[128 * 1024];
char g_file[4096] = "";   // the file a crash is also written to
int g_open = -1;          // (while a crash is reported)

template <class... A>
void say(const char* format, A... args) {
    char line[512];
    const int n = std::snprintf(line, sizeof line, format, args...);
    if (n <= 0) return;
    const std::size_t size = std::min(static_cast<std::size_t>(n), sizeof line - 1);
    for (const int to : {STDERR_FILENO, g_open})
        if (to >= 0 && ::write(to, line, size) < 0) continue;   // (nothing to be done about it)
}

void open_file() {
    if (g_file[0] == 0) return;
    g_open = ::open(g_file, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
    if (g_open < 0) return;
    // (the time in seconds since 1970: the calendar's functions take a lock, which the crashed thread may hold)
    char stamp[64];
    const int n = std::snprintf(stamp, sizeof stamp, "@%lld [%ld] ", static_cast<long long>(::time(nullptr)), static_cast<long>(::getpid()));
    if (n > 0 && ::write(g_open, stamp, static_cast<std::size_t>(n)) < 0) return;
}

// A module and an offset into it, which `addr2line -e <module> <offset>` names.
void say_where(const void* address) {
    Dl_info about{};
    const char* name = "?";
    auto offset = reinterpret_cast<std::uintptr_t>(address);
    if (::dladdr(address, &about) != 0 && about.dli_fname != nullptr) {
        const char* const slash = std::strrchr(about.dli_fname, '/');
        name = slash != nullptr ? slash + 1 : about.dli_fname;
        offset -= reinterpret_cast<std::uintptr_t>(about.dli_fbase);
    }
    say("  %s+0x%llx\n", name, static_cast<unsigned long long>(offset));
}

struct Place {
    std::uintptr_t pc = 0, sp = 0;
    const char* doing = "using";   // what it did with the address
};

Place place_of(const ucontext_t& context) {
    Place p;
#if defined(__x86_64__)
    p.pc = static_cast<std::uintptr_t>(context.uc_mcontext.gregs[REG_RIP]);
    p.sp = static_cast<std::uintptr_t>(context.uc_mcontext.gregs[REG_RSP]);
    const auto why = context.uc_mcontext.gregs[REG_ERR];   // (the processor's page fault code: 2 a write, 10h an instruction fetch)
    p.doing = (why & 0x10) != 0 ? "running" : (why & 2) != 0 ? "writing" : "reading";
#elif defined(__aarch64__)
    p.pc = context.uc_mcontext.pc;
    p.sp = context.uc_mcontext.sp;
#else
    (void)context;
#endif
    return p;
}

unsigned long number_of(int signal, std::uintptr_t address, std::uintptr_t sp) {
    constexpr std::uintptr_t kNear = 64 * 1024;
    switch (signal) {
        case SIGFPE: return 0xC0000094;
        case SIGILL: return 0xC000001D;
        default: return sp != 0 && address + kNear > sp && address < sp + kNear ? 0xC00000FD : 0xC0000005;   // (at the stack's end: it ran out)
    }
}

void report_crash(int signal, siginfo_t* what, void* raw) {
    open_file();
    const Place at = place_of(*static_cast<const ucontext_t*>(raw));
    const auto address = reinterpret_cast<std::uintptr_t>(what->si_addr);
    const bool sent = what->si_code <= 0;   // (by kill: no address goes with it)
    const bool memory = signal == SIGSEGV || signal == SIGBUS;
    say("codebreaker: crashed: exception 0x%08lX at\n", number_of(signal, sent ? 0 : address, at.sp));
    say_where(reinterpret_cast<const void*>(at.pc));
    if (memory && !sent) say("  (%s address 0x%llx)\n", at.doing, static_cast<unsigned long long>(address));
    void* frames[40];
    const int count = ::backtrace(frames, 40);
    int from = 0;   // (past this handler's own frames, to the caller of what crashed)
    while (from < count && reinterpret_cast<std::uintptr_t>(frames[from]) != at.pc) ++from;
    from = from < count ? from + 1 : std::min(count, 2);
    say("called from\n");
    for (int i = from; i < count && i < from + 32; ++i) say_where(frames[i]);
    if (g_open >= 0) ::close(g_open);
    g_open = -1;
    // the process ends as it would have (SA_RESETHAND gave the signal back): by the signal, with the system's core dump
    if (sent) ::raise(signal);
}

}  // namespace

void crashes_to_file(const std::filesystem::path& file) {
    const std::string name = file.string();
    if (name.size() < sizeof g_file) std::memcpy(g_file, name.c_str(), name.size() + 1);
    else g_file[0] = 0;
}

void report_crashes() {
    void* first[1];
    ::backtrace(first, 1);   // (the first call loads a library, which a crashed program must not)
    stack_t stack{};         // (the main thread's: another thread whose stack runs out ends without a report)
    stack.ss_sp = g_stack;
    stack.ss_size = sizeof g_stack;
    ::sigaltstack(&stack, nullptr);
    struct sigaction action{};
    action.sa_sigaction = &report_crash;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | static_cast<int>(SA_RESETHAND);
    ::sigemptyset(&action.sa_mask);
    for (const int signal : kSignals) ::sigaction(signal, &action, nullptr);
}

}  // namespace cb::app
