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

}  // namespace

#ifdef _MSC_VER

std::uint32_t cb::run_guarded(void (*operation)(void*), void* context) {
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
    Guard guard;
    if (returned(guard, operation, context)) return 0;
    reinterpret_cast<NT_TIB*>(NtCurrentTeb())->ExceptionList = guard.handlers;
    if (guard.code == EXCEPTION_STACK_OVERFLOW) _resetstkoflw();   // (the page that catches the next one)
    return guard.code;
}

#endif
#else

std::uint32_t cb::run_guarded(void (*operation)(void*), void* context) {
    operation(context);
    return 0;
}

#endif
