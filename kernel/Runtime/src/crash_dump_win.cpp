// The Windows implementation of core/crash_dump.hpp. cb-unity: alone (the Windows headers' macros)
// The writing is done by a thread that waits for it from the start: the one that crashed may have no stack left. Nothing is asked of the
// C++ heap, which may be what broke.
#ifdef _WIN32
#include "core/crash_dump.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <dbghelp.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>

namespace cb {

namespace {

constexpr DWORD kLongest = 60'000;   // milliseconds: a dump that takes longer is given up

using MiniDump = decltype(&MiniDumpWriteDump);

wchar_t text_file[1024], dump_file[1024];
MiniDump write_minidump;
HANDLE crashed, written;   // events
EXCEPTION_POINTERS* what;
DWORD crashed_thread, writer;
volatile LONG reported;

template <class... A>
void say(HANDLE file, const char* format, A... values) {
    char line[512];
    const int size = std::snprintf(line, sizeof line, format, values...);
    DWORD wrote = 0;
    if (size > 0) WriteFile(file, line, static_cast<DWORD>(std::min<std::size_t>(static_cast<std::size_t>(size), sizeof line - 1)), &wrote, nullptr);
}

void say_place(HANDLE file, std::uintptr_t address) {
    HMODULE module = nullptr;
    char path[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(address), &module)) {
        GetModuleFileNameA(module, path, MAX_PATH);
        path[MAX_PATH - 1] = 0;
    }
    const char* name = path;
    for (const char* c = path; *c != 0; ++c)
        if (*c == '\\' || *c == '/') name = c + 1;
    say(file, "  %s+0x%llx\n", name, static_cast<unsigned long long>(address - reinterpret_cast<std::uintptr_t>(module)));
}

// Where a thread that stands still is and will return to, from its registers.
struct Stack {
    std::uintptr_t places[64];
    int count = 0;
};

void read_stack([[maybe_unused]] CONTEXT context, Stack& stack) {
    stack.count = 0;
#if defined(_M_X64) || defined(__x86_64__)
    while (context.Rip != 0 && stack.count < static_cast<int>(std::size(stack.places))) {
        stack.places[stack.count++] = context.Rip;
        DWORD64 image = 0;
        if (const PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &image, nullptr)) {
            void* data = nullptr;
            DWORD64 frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, context.Rip, function, &context, &data, &frame, nullptr);
            continue;
        }
        // no unwind tables: a function that calls nothing, with its return address on top of the stack, or code made while running
        DWORD64 back = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(context.Rsp), &back, sizeof back, nullptr)) return;
        context.Rip = back;
        context.Rsp += sizeof back;
    }
#endif
}

void say_stack(HANDLE file, const Stack& stack) {
    for (int i = 0; i < stack.count; ++i) say_place(file, stack.places[i]);
    if (stack.count == 0) say(file, "  (see the dump)\n");
}

void say_others(HANDLE file) {
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (all == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 entry{};
    entry.dwSize = sizeof entry;
    for (BOOL more = Thread32First(all, &entry); more; more = Thread32Next(all, &entry)) {
        if (entry.th32OwnerProcessID != GetCurrentProcessId() || entry.th32ThreadID == crashed_thread || entry.th32ThreadID == GetCurrentThreadId()) continue;
        const HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, entry.th32ThreadID);
        if (thread == nullptr) continue;
        CONTEXT context{};
        context.ContextFlags = CONTEXT_FULL;
        // (it runs on before anything is written: it may hold a lock that the writing takes)
        Stack stack;
        if (SuspendThread(thread) != static_cast<DWORD>(-1)) {
            if (GetThreadContext(thread, &context)) read_stack(context, stack);
            ResumeThread(thread);
        }
        CloseHandle(thread);
        say(file, "thread %lu\n", entry.th32ThreadID);
        say_stack(file, stack);
    }
    CloseHandle(all);
}

void write_text(HANDLE file) {
    const EXCEPTION_RECORD& record = *what->ExceptionRecord;
    say(file, "%s\n", GetCommandLineA());
    say(file, "exception 0x%08lX", record.ExceptionCode);
    if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2)
        say(file, ", %s 0x%llx", record.ExceptionInformation[0] == 0 ? "reading" : record.ExceptionInformation[0] == 1 ? "writing" : "running",
            static_cast<unsigned long long>(record.ExceptionInformation[1]));
    say(file, ", thread %lu\n", crashed_thread);
    Stack stack;
    read_stack(*what->ContextRecord, stack);
    say_stack(file, stack);
    say_others(file);
}

void write_dump(HANDLE file) {
    MINIDUMP_EXCEPTION_INFORMATION information{crashed_thread, what, FALSE};
    constexpr int kKind = MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules;
    if (write_minidump != nullptr) write_minidump(GetCurrentProcess(), GetCurrentProcessId(), file, static_cast<MINIDUMP_TYPE>(kKind), &information, nullptr, nullptr);
}

void write_file_with(const wchar_t* name, void (*write)(HANDLE)) {
    const HANDLE file = CreateFileW(name, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    write(file);
    CloseHandle(file);
}

DWORD WINAPI wait_for_crash(void*) {
    writer = GetCurrentThreadId();
    if (WaitForSingleObject(crashed, INFINITE) != WAIT_OBJECT_0) return 0;
    write_file_with(dump_file, write_dump);
    write_file_with(text_file, write_text);
    SetEvent(written);
    return 0;
}

LONG WINAPI report(EXCEPTION_POINTERS* pointers) {
    if (GetCurrentThreadId() == writer) return EXCEPTION_CONTINUE_SEARCH;   // (the writing itself crashed)
    if (InterlockedExchange(&reported, 1) == 0) {
        what = pointers;
        crashed_thread = GetCurrentThreadId();
        SetEvent(crashed);
    }
    WaitForSingleObject(written, kLongest);   // (a second thread that crashes waits for the first one's)
    return EXCEPTION_CONTINUE_SEARCH;
}

// Whether a thread's calls go through code of no module: code made while running, as an emulator's. Windows has no table for unwinding that, may lose its way
// there, and then ends the process without asking the filter.
bool runs_through_made_code([[maybe_unused]] const CONTEXT& context) {
#if defined(_M_X64) || defined(__x86_64__)
    Stack stack;
    read_stack(context, stack);
    for (int i = 0; i < stack.count; ++i) {
        void* const place = reinterpret_cast<void*>(stack.places[i]);
        void* image = nullptr;
        if (RtlPcToFileHeader(place, &image) != nullptr) continue;
        MEMORY_BASIC_INFORMATION region{};
        constexpr DWORD kRuns = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        // (a call through a wrong pointer is not code at all)
        if (VirtualQuery(place, &region, sizeof region) != 0 && region.State == MEM_COMMIT && (region.Protect & kRuns) != 0) return true;
    }
#endif
    return false;
}

// Asked first, after the program's other handlers of this kind: only what the filter might not see is reported here. What is left may still be dealt with by
// the code it happened in, and is no crash then.
LONG CALLBACK report_what_the_filter_misses(EXCEPTION_POINTERS* pointers) {
    const DWORD code = pointers->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_PRIV_INSTRUCTION && code != EXCEPTION_INT_DIVIDE_BY_ZERO)
        return EXCEPTION_CONTINUE_SEARCH;
    return runs_through_made_code(*pointers->ContextRecord) ? report(pointers) : EXCEPTION_CONTINUE_SEARCH;
}

bool keep(const std::wstring& name, wchar_t (&room)[1024]) {
    if (name.size() >= std::size(room)) return false;
    std::copy_n(name.c_str(), name.size() + 1, room);
    return true;
}

}  // namespace

void write_crashes_to(const std::filesystem::path& folder) {
    const std::wstring name = (std::filesystem::absolute(folder) / ("crash-" + std::to_string(GetCurrentProcessId()))).wstring();
    if (crashed != nullptr || !keep(name + L".txt", text_file) || !keep(name + L".dmp", dump_file)) return;
    if (const HMODULE library = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
        write_minidump = reinterpret_cast<MiniDump>(reinterpret_cast<void*>(GetProcAddress(library, "MiniDumpWriteDump")));
    crashed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    written = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const HANDLE thread = CreateThread(nullptr, 0, wait_for_crash, nullptr, 0, nullptr);
    if (crashed == nullptr || written == nullptr || thread == nullptr) return;
    CloseHandle(thread);
    SetUnhandledExceptionFilter(report);
    AddVectoredExceptionHandler(0, report_what_the_filter_misses);
}

}  // namespace cb
#endif
