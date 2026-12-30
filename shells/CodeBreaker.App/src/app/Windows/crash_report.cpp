// app/Windows/crash_report.cpp -- see crash_report.hpp.
// cb-unity: alone
#include "app/crash_report.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace cb::app {

namespace {

// The file a crash is also written to, settled beforehand: a crashed program should ask for no memory.
wchar_t g_file[1024] = L"";
HANDLE g_open = INVALID_HANDLE_VALUE;   // (while a crash is reported)

template <class... A>
void say(const char* format, A... args) {
    char line[MAX_PATH + 128];
    const int n = std::snprintf(line, sizeof line, format, args...);
    if (n <= 0) return;
    std::fputs(line, stderr);
    DWORD wrote = 0;
    if (g_open != INVALID_HANDLE_VALUE) WriteFile(g_open, line, static_cast<DWORD>(std::min<std::size_t>(static_cast<std::size_t>(n), sizeof line - 1)), &wrote, nullptr);
}

void open_file() {
    if (g_file[0] == 0) return;
    g_open = CreateFileW(g_file, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_open == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[64];   // (as core/log.cpp writes it)
    const int n = std::snprintf(stamp, sizeof stamp, "%04d-%02d-%02d %02d:%02d:%02d %s [%lu] ", t.wYear, t.wMonth, t.wDay, t.wHour % 12 == 0 ? 12 : t.wHour % 12,
                                t.wMinute, t.wSecond, t.wHour < 12 ? "AM" : "PM", static_cast<unsigned long>(GetCurrentProcessId()));
    DWORD wrote = 0;
    if (n > 0) WriteFile(g_open, stamp, static_cast<DWORD>(n), &wrote, nullptr);
}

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
    say("  %s+0x%llx\n", name, static_cast<unsigned long long>(module != nullptr ? offset : reinterpret_cast<std::uintptr_t>(address)));
}

LONG WINAPI report_crash(EXCEPTION_POINTERS* e) {
    const EXCEPTION_RECORD& r = *e->ExceptionRecord;
    open_file();
    say("codebreaker: crashed: exception 0x%08lX at\n", static_cast<unsigned long>(r.ExceptionCode));
    say_where(r.ExceptionAddress);
    if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r.NumberParameters >= 2)
        say("  (%s address 0x%llx)\n", r.ExceptionInformation[0] == 0 ? "reading" : r.ExceptionInformation[0] == 1 ? "writing" : "running",
                     static_cast<unsigned long long>(r.ExceptionInformation[1]));
    // the faulting thread's stack, from the exception's context
    CONTEXT context = *e->ContextRecord;
    say("called from\n");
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
    if (g_open != INVALID_HANDLE_VALUE) CloseHandle(g_open);
    g_open = INVALID_HANDLE_VALUE;
    return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void report_crashes() { SetUnhandledExceptionFilter(&report_crash); }

void crashes_to_file(const std::filesystem::path& file) {
    const std::wstring name = file.wstring();
    if (name.size() < std::size(g_file)) std::copy_n(name.c_str(), name.size() + 1, g_file);
    else g_file[0] = 0;
}

}  // namespace cb::app
