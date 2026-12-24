// app/Windows/crash_report.cpp -- see crash_report.hpp.
// cb-unity: alone
#include "app/crash_report.hpp"

#include <cstdint>
#include <cstdio>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace cb::app {

namespace {

// A crash says what it was and where, on stderr, before the process ends: without it a crash ends a long run with no output at
// all (a `check` of kernel32 once ended so after 14 minutes). Each frame is a module and an offset into it, which the linker's map
// of that module names.
void say_where(const void* address) {
    HMODULE module = nullptr;
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCSTR>(address), &module) &&
        module != nullptr) {
        char path[MAX_PATH];
        if (const DWORD n = GetModuleFileNameA(module, path, MAX_PATH); n > 0 && n < MAX_PATH) {
            const char* base = path;
            for (const char* c = path; *c; ++c)
                if (*c == '\\' || *c == '/') base = c + 1;
            lstrcpynA(name, base, MAX_PATH);
        }
    }
    const auto offset = reinterpret_cast<std::uintptr_t>(address) - reinterpret_cast<std::uintptr_t>(module);
    std::fprintf(stderr, "  %s+0x%llx\n", name, static_cast<unsigned long long>(module != nullptr ? offset : reinterpret_cast<std::uintptr_t>(address)));
}

LONG WINAPI report_crash(EXCEPTION_POINTERS* e) {
    const EXCEPTION_RECORD& r = *e->ExceptionRecord;
    std::fprintf(stderr, "codebreaker: crashed: exception 0x%08lX at\n", static_cast<unsigned long>(r.ExceptionCode));
    say_where(r.ExceptionAddress);
    if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r.NumberParameters >= 2)
        std::fprintf(stderr, "  (%s address 0x%llx)\n", r.ExceptionInformation[0] == 0 ? "reading" : r.ExceptionInformation[0] == 1 ? "writing" : "running",
                     static_cast<unsigned long long>(r.ExceptionInformation[1]));
    // the faulting thread's stack, from the exception's context
    CONTEXT context = *e->ContextRecord;
    std::fprintf(stderr, "called from\n");
#if defined(_M_X64) || defined(__x86_64__) || defined(_M_ARM64) || defined(__aarch64__)
    // x64 and ARM64 describe every frame in the image's unwind tables
#if defined(_M_X64) || defined(__x86_64__)
    DWORD64& pc = context.Rip;
    DWORD64& sp = context.Rsp;
#else
    DWORD64& pc = context.Pc;
    DWORD64& sp = context.Sp;
#endif
    for (int depth = 0; depth < 32 && pc != 0; ++depth) {
        DWORD64 image_base = 0;
        PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(pc, &image_base, nullptr);
        if (f == nullptr) {   // (a leaf: its return address is on top of the stack)
            pc = *reinterpret_cast<DWORD64*>(sp);
            sp += 8;
        } else {
            void* handler_data = nullptr;
            DWORD64 frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, pc, f, &context, &handler_data, &frame, nullptr);
        }
        if (pc != 0) say_where(reinterpret_cast<const void*>(pc));
    }
#elif defined(_M_IX86) || defined(__i386__)
    // x86 has no unwind tables: follow the chain of saved frame pointers (a frame is [saved ebp][return address])
    auto frame = reinterpret_cast<const std::uintptr_t*>(static_cast<std::uintptr_t>(context.Ebp));
    for (int depth = 0; depth < 32 && frame != nullptr; ++depth) {
        const std::uintptr_t ret = frame[1];
        if (ret == 0) break;
        say_where(reinterpret_cast<const void*>(ret));
        const auto next = reinterpret_cast<const std::uintptr_t*>(frame[0]);
        if (next <= frame) break;   // the chain must climb
        frame = next;
    }
#else
    (void)context;   // an architecture whose frames this does not know: the faulting address above is all it says
#endif
    std::fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void report_crashes() { SetUnhandledExceptionFilter(&report_crash); }

}  // namespace cb::app
