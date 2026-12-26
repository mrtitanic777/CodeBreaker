// cb-unity: alone (the Windows headers' macros)
// core/crash_guard.cpp -- see crash_guard.hpp.
#include "core/crash_guard.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <malloc.h>

namespace {

bool is_crash(DWORD code) {
    return code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_ILLEGAL_INSTRUCTION || code == EXCEPTION_INT_DIVIDE_BY_ZERO ||
           code == EXCEPTION_STACK_OVERFLOW;
}

// Stack kept back on this thread for the time it runs out of it: Windows tells the thread's own handlers, on what is left. That is
// 4 to 8 KB otherwise, a good part of it the processor's registers (more with AVX-512), and where it is not enough the process ends.
void keep_stack_for_the_overflow() {
    thread_local bool t_kept = false;
    if (t_kept) return;
    t_kept = true;
    using Guarantee = BOOL(WINAPI*)(PULONG);   // (looked up: 32-bit Windows XP has none)
    static const auto guarantee =
        reinterpret_cast<Guarantee>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadStackGuarantee")));
    if (guarantee == nullptr) return;
    ULONG now = 0;   // (0 asks)
    if (guarantee(&now) == 0) return;
    ULONG room = 64 * 1024;
    if (now < room) guarantee(&room);
}

}  // namespace

#ifdef _MSC_VER

std::uint32_t cb::run_guarded(void (*operation)(void*), void* context) {
    keep_stack_for_the_overflow();
    DWORD code = 0;
    __try {
        operation(context);
        return 0;
    } __except (is_crash(code = _exception_code()) ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
    }
    if (code == EXCEPTION_STACK_OVERFLOW) _resetstkoflw();   // (the page that catches the next one)
    return code;
}

#else   // (MinGW has no __try: a handler of the process's sends the thread that crashed back to where its operation began)

namespace {

struct Guard;
thread_local Guard* t_guard = nullptr;   // the innermost operation this thread runs guarded

LONG CALLBACK crashed(EXCEPTION_POINTERS* what);

struct Guard {
    void* place[5] = {};   // (__builtin_setjmp's)
    Guard* const outer = t_guard;
    DWORD code = 0;
    // (a 32-bit program's list of handlers, as it was before the operation)
    decltype(NT_TIB::ExceptionList) const handlers = reinterpret_cast<NT_TIB*>(NtCurrentTeb())->ExceptionList;
    // (after the handlers there are, as __except is: a fault one of them puts right, Unicorn's buffer growing, is no crash)
    PVOID const registered = AddVectoredExceptionHandler(0, &crashed);

    Guard() { t_guard = this; }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
    ~Guard() {
        t_guard = outer;
        if (registered != nullptr) RemoveVectoredExceptionHandler(registered);
    }
};

[[noreturn]] void go_back() {
    __builtin_longjmp(t_guard->place, 1);
}

LONG CALLBACK crashed(EXCEPTION_POINTERS* what) {
    Guard* const guard = t_guard;
    if (guard == nullptr || guard->code != 0 || !is_crash(what->ExceptionRecord->ExceptionCode)) return EXCEPTION_CONTINUE_SEARCH;
    guard->code = what->ExceptionRecord->ExceptionCode;
    // the thread goes on in go_back, on the stack just below the guard's own frame: what the operation had there is given up
    const ULONG_PTR stack = (reinterpret_cast<ULONG_PTR>(guard) & ~ULONG_PTR{15}) - 1024 - sizeof(void*);
#ifdef _WIN64
    what->ContextRecord->Rip = reinterpret_cast<ULONG_PTR>(&go_back);
    what->ContextRecord->Rsp = stack;
#else
    what->ContextRecord->Eip = reinterpret_cast<ULONG_PTR>(&go_back);
    what->ContextRecord->Esp = stack;
#endif
    return EXCEPTION_CONTINUE_EXECUTION;
}

// Whether the operation returned. (Apart from run_guarded, whose guard must be destroyed on both ways out.)
__attribute__((noinline)) bool returned(Guard& guard, void (*operation)(void*), void* context) {
    if (__builtin_setjmp(guard.place) != 0) return false;
    operation(context);
    return true;
}

}  // namespace

std::uint32_t cb::run_guarded(void (*operation)(void*), void* context) {
    keep_stack_for_the_overflow();
    Guard guard;
    if (returned(guard, operation, context)) return 0;
    reinterpret_cast<NT_TIB*>(NtCurrentTeb())->ExceptionList = guard.handlers;
    if (guard.code == EXCEPTION_STACK_OVERFLOW) _resetstkoflw();   // (the page that catches the next one)
    return guard.code;
}

#endif
#else   // (elsewhere a crash is a signal: its handler jumps back to where the thread's operation began)

#include <csetjmp>
#include <csignal>
#include <cstddef>
#include <iterator>
#include <memory>

#include <signal.h>
#include <ucontext.h>

namespace {

struct Guard {
    sigjmp_buf place;
    Guard* outer = nullptr;
    volatile std::uint32_t code = 0;
};
thread_local Guard* t_guard = nullptr;   // the innermost operation this thread runs guarded

constexpr int kCrashes[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL};
struct sigaction g_before[std::size(kCrashes)];   // what each signal did before: it still does that where no operation is guarded

// The stack a handler runs on: the thread's own may be what ran out. A thread that has one already (crash_report's) keeps it.
class HandlerStack {
public:
    HandlerStack() {
        stack_t had{};
        if (::sigaltstack(nullptr, &had) == 0 && (had.ss_flags & SS_DISABLE) == 0) return;
        memory_ = std::make_unique<std::byte[]>(kSize);
        stack_t mine{};
        mine.ss_sp = memory_.get();
        mine.ss_size = kSize;
        ::sigaltstack(&mine, nullptr);
    }
    HandlerStack(const HandlerStack&) = delete;
    HandlerStack& operator=(const HandlerStack&) = delete;
    ~HandlerStack() {
        if (memory_ == nullptr) return;
        stack_t none{};
        none.ss_flags = SS_DISABLE;
        ::sigaltstack(&none, nullptr);
    }

private:
    static constexpr std::size_t kSize = 64 * 1024;
    std::unique_ptr<std::byte[]> memory_;
};

std::uintptr_t stack_pointer(const void* context) {
    [[maybe_unused]] const auto& machine = static_cast<const ucontext_t*>(context)->uc_mcontext;
#if defined(__x86_64__)
    return static_cast<std::uintptr_t>(machine.gregs[REG_RSP]);
#elif defined(__i386__)
    return static_cast<std::uintptr_t>(machine.gregs[REG_ESP]);
#elif defined(__aarch64__)
    return static_cast<std::uintptr_t>(machine.sp);
#else
    return 0;
#endif
}

std::uint32_t number_of(int signal, std::uintptr_t address, std::uintptr_t stack) {
    constexpr std::uintptr_t kNear = 64 * 1024;
    if (signal == SIGFPE) return 0xC0000094;
    if (signal == SIGILL) return 0xC000001D;
    return stack != 0 && address + kNear > stack && address < stack + kNear ? 0xC00000FD : 0xC0000005;   // (at the stack's end: it ran out)
}

void crashed(int signal, siginfo_t* what, void* context) {
    Guard* const guard = t_guard;
    if (guard != nullptr && what->si_code > 0) {   // (0 and less: another process sent it)
        guard->code = number_of(signal, reinterpret_cast<std::uintptr_t>(what->si_addr), stack_pointer(context));
        siglongjmp(guard->place, 1);
    }
    for (std::size_t i = 0; i < std::size(kCrashes); ++i) {
        if (kCrashes[i] != signal) continue;
        const struct sigaction& before = g_before[i];
        const bool own = (before.sa_flags & SA_SIGINFO) != 0 || (before.sa_handler != SIG_DFL && before.sa_handler != SIG_IGN);
        if (own && (before.sa_flags & SA_SIGINFO) != 0)
            before.sa_sigaction(signal, what, context);
        else if (own)
            before.sa_handler(signal);
        if (own && (before.sa_flags & static_cast<int>(SA_RESETHAND)) == 0) return;
        ::signal(signal, SIG_DFL);   // (the instruction runs again and the process ends as it would have)
        if (what->si_code <= 0) ::raise(signal);
    }
}

bool handle_crashes() {
    struct sigaction action{};
    action.sa_sigaction = &crashed;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (std::size_t i = 0; i < std::size(kCrashes); ++i) {
        ::sigaction(kCrashes[i], nullptr, &g_before[i]);   // (known before the handler that reads it can run)
        ::sigaction(kCrashes[i], &action, nullptr);
    }
    return true;
}

// Whether the operation returned. (Apart from run_guarded, whose guard is taken off on every way out.)
__attribute__((noinline)) bool returned(Guard& guard, void (*operation)(void*), void* context) {
    if (sigsetjmp(guard.place, 1) != 0) return false;
    operation(context);
    return true;
}

}  // namespace

std::uint32_t cb::run_guarded(void (*operation)(void*), void* context) {
    [[maybe_unused]] static const bool handled = handle_crashes();
    [[maybe_unused]] thread_local const HandlerStack stack;
    Guard guard;
    struct Within {
        explicit Within(Guard& g) { g.outer = t_guard, t_guard = &g; }
        Within(const Within&) = delete;
        Within& operator=(const Within&) = delete;
        ~Within() { t_guard = t_guard->outer; }
    } const within(guard);
    return returned(guard, operation, context) ? 0 : guard.code;
}

#endif
