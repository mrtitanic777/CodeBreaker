// platform.h on Windows: the runtime's first host.
#include "platform/platform.h"

#include <windows.h>
#include <bcrypt.h>
#include <conio.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <mutex>
#include <utility>
#include <vector>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "winmm.lib")

namespace platform
{
    namespace
    {
        std::wstring Wide(const std::string& text)
        {
            std::wstring wide(size_t(MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0)), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), wide.data(), int(wide.size()));
            return wide;
        }

        std::string Narrow(const std::wstring& text)
        {
            std::string narrow(size_t(WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr)), '\0');
            WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), narrow.data(), int(narrow.size()), nullptr, nullptr);
            return narrow;
        }

        HMODULE ModuleOf(const void* address)
        {
            HMODULE m = nullptr;
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               static_cast<LPCWSTR>(address), &m);
            return m;
        }

        // The title's program: the module of what SetProgram was given; until then the runtime's own.
        constinit std::atomic<HMODULE> g_program = nullptr;
        HMODULE ProgramModule()
        {
            const HMODULE program = g_program;
            return program ? program : ModuleOf(reinterpret_cast<const void*>(&ProgramModule));
        }

        DWORD ToHostProtect(Protection protection, bool guard)
        {
            DWORD host = protection == Protection::kReadWrite ? PAGE_READWRITE
                : protection == Protection::kReadOnly         ? PAGE_READONLY
                                                              : PAGE_NOACCESS;
            if (guard && host != PAGE_NOACCESS)
                host |= PAGE_GUARD;
            return host;
        }

        HANDLE g_physical = nullptr;
        uint64_t g_physicalSize = 0;
    }

    // ---- the program ----

    void SetProgram(const void* address)
    {
        g_program = ModuleOf(address);
    }

    std::filesystem::path ProgramPath()
    {
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(ProgramModule(), path, MAX_PATH);
        return std::filesystem::path(path);
    }

    uintptr_t ProgramBase()
    {
        return reinterpret_cast<uintptr_t>(ProgramModule());
    }

    void ShowFatalError(const std::string& text)
    {
        MessageBoxW(nullptr, Wide(text).c_str(), L"Xbox 360", MB_OK | MB_ICONERROR | MB_TOPMOST);
    }

    bool HasConsole()
    {
        return GetConsoleWindow() != nullptr;
    }

    void PauseIfOwnConsole()
    {
        DWORD processes[2];
        if (GetConsoleProcessList(processes, 2) == 1)
        {
            std::fprintf(stderr, "\nPress any key to close this window.\n");
            _getch();
        }
    }

    [[noreturn]] void EndProcess(int code)
    {
        TerminateProcess(GetCurrentProcess(), UINT(code));
        std::_Exit(code);
    }

    void DebugOutput(const std::string& line)
    {
        OutputDebugStringW(Wide(line + "\n").c_str());
    }

    std::optional<std::string> GetEnv(const std::string& name)
    {
        const std::wstring wide = Wide(name);
        const DWORD size = GetEnvironmentVariableW(wide.c_str(), nullptr, 0);
        if (size == 0)
            return std::nullopt;
        std::wstring value(size, L'\0');
        value.resize(GetEnvironmentVariableW(wide.c_str(), value.data(), size));
        return Narrow(value);
    }

    void SetEnv(const std::string& name, const std::string& value)
    {
        // Both copies: the system's (processes started later) and the C runtime's (std::getenv in this process).
        SetEnvironmentVariableW(Wide(name).c_str(), Wide(value).c_str());
        _putenv_s(name.c_str(), value.c_str());
    }

    void RaiseProcessPriority()
    {
        SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    }

    bool SpreadOverCores()
    {
        ULONG size = 0;
        GetSystemCpuSetInformation(nullptr, 0, &size, GetCurrentProcess(), 0);
        std::vector<uint8_t> buffer(size);
        if (size == 0 || !GetSystemCpuSetInformation(reinterpret_cast<SYSTEM_CPU_SET_INFORMATION*>(buffer.data()), size,
                                                     &size, GetCurrentProcess(), 0))
            return false;
        std::vector<ULONG> first; // each core's first logical processor
        std::vector<std::pair<WORD, BYTE>> cores;
        size_t logical = 0;
        for (size_t at = 0; at + sizeof(SYSTEM_CPU_SET_INFORMATION) <= size;)
        {
            const auto& info = *reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(buffer.data() + at);
            if (info.Size == 0)
                break;
            at += info.Size;
            if (info.Type != CpuSetInformation)
                continue;
            logical++;
            const std::pair<WORD, BYTE> core{ info.CpuSet.Group, info.CpuSet.CoreIndex };
            if (std::find(cores.begin(), cores.end(), core) != cores.end())
                continue;
            cores.push_back(core);
            first.push_back(info.CpuSet.Id);
        }
        return first.size() >= 6 && logical > first.size() &&
               SetProcessDefaultCpuSets(GetCurrentProcess(), first.data(), ULONG(first.size()));
    }

    std::string CodeAddressName(const void* address)
    {
        const HMODULE m = ModuleOf(address);
        if (!m)
            return "?";
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(m, path, MAX_PATH);
        return std::format("{}+{:X}", Narrow(std::filesystem::path(path).filename().wstring()),
                           reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(m));
    }

    void RandomBytes(void* out, size_t size)
    {
        BCryptGenRandom(nullptr, static_cast<PUCHAR>(out), ULONG(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    }

    // ---- time ----

    uint64_t TickCount()
    {
        return GetTickCount64();
    }

    uint64_t PerformanceCounter()
    {
        LARGE_INTEGER v;
        QueryPerformanceCounter(&v);
        return uint64_t(v.QuadPart);
    }

    uint64_t PerformanceFrequency()
    {
        static const uint64_t frequency = [] {
            LARGE_INTEGER v;
            QueryPerformanceFrequency(&v);
            return uint64_t(v.QuadPart);
        }();
        return frequency;
    }

    uint64_t FileTimeNow()
    {
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        return uint64_t(ft.dwHighDateTime) << 32 | ft.dwLowDateTime;
    }

    void RequestFineTimer()
    {
        static std::once_flag once;
        std::call_once(once, [] { timeBeginPeriod(1); });
    }

    void SleepMs(uint32_t ms)
    {
        ::Sleep(ms == kForever ? INFINITE : DWORD(ms));
    }

    void YieldThread()
    {
        SwitchToThread();
    }

    TimeZone CurrentTimeZone()
    {
        TIME_ZONE_INFORMATION tz{};
        GetTimeZoneInformation(&tz);
        const auto date = [](const SYSTEMTIME& s) {
            return DateTime{ s.wYear, s.wMonth, s.wDayOfWeek, s.wDay, s.wHour, s.wMinute, s.wSecond, s.wMilliseconds };
        };
        TimeZone out;
        out.bias = tz.Bias;
        out.standardBias = tz.StandardBias;
        out.daylightBias = tz.DaylightBias;
        out.standardName.assign(reinterpret_cast<const char16_t*>(tz.StandardName));
        out.daylightName.assign(reinterpret_cast<const char16_t*>(tz.DaylightName));
        out.standardDate = date(tz.StandardDate);
        out.daylightDate = date(tz.DaylightDate);
        DYNAMIC_TIME_ZONE_INFORMATION dynamic{};
        out.daylightAdjustmentOff = GetDynamicTimeZoneInformation(&dynamic) != TIME_ZONE_ID_INVALID && dynamic.DynamicDaylightTimeDisabled;
        return out;
    }

    bool Uses24HourClock()
    {
        wchar_t clock[4] = {};
        return GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_ITIME, clock, 4) && clock[0] == L'1';
    }

    // ---- guest memory ----

    uint8_t* ReserveGuestSpace(const std::vector<GuestRegion>& regions, uint64_t physicalSize, std::string& error)
    {
        // Windows 10 placeholders (VirtualAlloc2 / MapViewOfFile3, looked up at run time; present since version 1803): one
        // placeholder for the whole space, split region by region, each then reserved or replaced by a view.
        using VirtualAlloc2Fn = PVOID(WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
        using MapViewOfFile3Fn = PVOID(WINAPI*)(HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
        const HMODULE kernelbase = GetModuleHandleW(L"kernelbase.dll");
        const auto virtualAlloc2 = reinterpret_cast<VirtualAlloc2Fn>(GetProcAddress(kernelbase, "VirtualAlloc2"));
        const auto mapViewOfFile3 = reinterpret_cast<MapViewOfFile3Fn>(GetProcAddress(kernelbase, "MapViewOfFile3"));
        if (!virtualAlloc2 || !mapViewOfFile3)
        {
            error = "Windows 10 version 1803 or newer is required (VirtualAlloc2/MapViewOfFile3 not found)";
            return nullptr;
        }
        const HANDLE process = GetCurrentProcess();
        uint64_t total = 0;
        for (const GuestRegion& r : regions)
            total += r.size;
        auto* base = static_cast<uint8_t*>(virtualAlloc2(process, nullptr, SIZE_T(total), MEM_RESERVE | MEM_RESERVE_PLACEHOLDER,
                                                         PAGE_NOACCESS, nullptr, 0));
        if (!base)
        {
            error = std::format("cannot reserve {:X} bytes of address space ({})", total, LastError());
            return nullptr;
        }
        // Physical memory: one pagefile-backed section, committed as a whole (SEC_COMMIT; host RAM is only used for pages
        // that are touched). Fully committed, a view of it can also be opened by Direct3D 12 as a heap
        // (OpenExistingHeapFromAddress rejects SEC_RESERVE views), so the GPU reads and writes guest memory directly.
        g_physical = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE | SEC_COMMIT, DWORD(physicalSize >> 32),
                                        DWORD(physicalSize), nullptr);
        g_physicalSize = physicalSize;
        if (!g_physical)
        {
            error = std::format("cannot create the physical memory section ({})", LastError());
            return nullptr;
        }
        uint64_t at = 0;
        for (const GuestRegion& r : regions)
        {
            // split this region off the rest of the placeholder (unless it is the rest)
            if (at + r.size < total && !VirtualFree(base + at, SIZE_T(r.size), MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER))
            {
                error = std::format("cannot split the address space at {:X} ({})", at, LastError());
                return nullptr;
            }
            const bool ok = r.physicalView
                ? mapViewOfFile3(g_physical, process, base + at, 0, SIZE_T(physicalSize), MEM_REPLACE_PLACEHOLDER, PAGE_READWRITE,
                                 nullptr, 0) != nullptr
                : virtualAlloc2(process, base + at, SIZE_T(r.size), MEM_RESERVE | MEM_REPLACE_PLACEHOLDER, PAGE_NOACCESS, nullptr,
                                0) != nullptr;
            if (!ok)
            {
                error = std::format("cannot {} at {:X} ({})", r.physicalView ? "map physical memory" : "reserve", at, LastError());
                return nullptr;
            }
            at += r.size;
        }
        return base;
    }

    void* PhysicalMemoryView()
    {
        static void* const view = g_physical ? MapViewOfFile(g_physical, FILE_MAP_ALL_ACCESS, 0, 0, SIZE_T(g_physicalSize)) : nullptr;
        return view;
    }

    bool Commit(void* address, size_t size, Protection protection, bool guard)
    {
        return VirtualAlloc(address, size, MEM_COMMIT, ToHostProtect(protection, guard)) != nullptr;
    }

    bool Protect(void* address, size_t size, Protection protection, bool guard)
    {
        DWORD old;
        return VirtualProtect(address, size, ToHostProtect(protection, guard), &old) != FALSE;
    }

    void Decommit(void* address, size_t size)
    {
        VirtualFree(address, size, MEM_DECOMMIT);
    }

    bool QueryPage(const void* address, bool& committed, Protection& protection)
    {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(address, &info, sizeof info) == 0)
            return false;
        committed = info.State == MEM_COMMIT;
        const DWORD p = info.Protect & 0xFF;
        protection = (p == PAGE_READWRITE || p == PAGE_EXECUTE_READWRITE || p == PAGE_WRITECOPY) ? Protection::kReadWrite
            : (p == PAGE_READONLY || p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE)               ? Protection::kReadOnly
                                                                                                : Protection::kNoAccess;
        return true;
    }

    std::string LastError()
    {
        return std::format("error {}", GetLastError());
    }

    // ---- faults ----

    namespace
    {
        constexpr DWORD kTrapFlag = 0x100;

        struct Registered
        {
            FaultHandler handler;
            PVOID cookie;
        };

        LONG Dispatch(FaultHandler handler, EXCEPTION_POINTERS* info)
        {
            const EXCEPTION_RECORD* record = info->ExceptionRecord;
            Fault fault;
            fault.code = record->ExceptionCode;
            fault.pc = record->ExceptionAddress;
            fault.system = info;
            fault.singleStep = (info->ContextRecord->EFlags & kTrapFlag) != 0;
            switch (record->ExceptionCode)
            {
            case EXCEPTION_ACCESS_VIOLATION:
            case EXCEPTION_GUARD_PAGE:
                fault.kind = record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION ? FaultKind::kAccessViolation : FaultKind::kGuardPage;
                if (record->NumberParameters >= 2)
                {
                    fault.write = record->ExceptionInformation[0] == 1;
                    fault.execute = record->ExceptionInformation[0] == 8;
                    fault.address = reinterpret_cast<const void*>(record->ExceptionInformation[1]);
                }
                break;
            case EXCEPTION_SINGLE_STEP:
                fault.kind = FaultKind::kSingleStep;
                fault.debugStatus = info->ContextRecord->Dr6;
                break;
            case EXCEPTION_STACK_OVERFLOW: fault.kind = FaultKind::kStackOverflow; break;
            case EXCEPTION_ILLEGAL_INSTRUCTION: fault.kind = FaultKind::kIllegalInstruction; break;
            default: fault.kind = FaultKind::kOther; break;
            }
            if (handler(fault) == FaultAction::kPass)
                return EXCEPTION_CONTINUE_SEARCH;
            if (fault.singleStep)
                info->ContextRecord->EFlags |= kTrapFlag;
            else
                info->ContextRecord->EFlags &= ~kTrapFlag;
            if (fault.kind == FaultKind::kSingleStep)
                info->ContextRecord->Dr6 = fault.debugStatus;
            return EXCEPTION_CONTINUE_EXECUTION;
        }

        // A vectored handler takes no context argument: one trampoline per slot, each calling its handler.
        constexpr int kSlots = 16;
        std::atomic<FaultHandler> g_handlers[kSlots];

        template <int N>
        LONG CALLBACK Trampoline(EXCEPTION_POINTERS* info)
        {
            return Dispatch(g_handlers[N].load(), info);
        }

        template <int... N>
        constexpr auto MakeTrampolines(std::integer_sequence<int, N...>)
        {
            return std::array<PVECTORED_EXCEPTION_HANDLER, sizeof...(N)>{ &Trampoline<N>... };
        }
    }

    void AddFaultHandler(FaultHandler handler, bool first)
    {
        static constexpr auto trampolines = MakeTrampolines(std::make_integer_sequence<int, kSlots>{});
        static std::atomic<int> used{ 0 };
        const int slot = used++;
        if (slot >= kSlots)
        {
            ShowFatalError("Too many fault handlers");
            EndProcess(1);
        }
        g_handlers[slot] = handler;
        AddVectoredExceptionHandler(first ? 1 : 0, trampolines[size_t(slot)]);
    }

    std::string HostStack(const Fault& fault)
    {
        // The host call stack as offsets into the program: its frames are the recompiled functions (sub_<address>), so
        // symbolized it is the guest call chain, also where the guest's LR does not say it (code the runtime called, an APC
        // or a callback). llvm-symbolizer --obj=<program> --relative-address reads them.
        if (!fault.system)
            return {};
        CONTEXT context = *static_cast<EXCEPTION_POINTERS*>(fault.system)->ContextRecord;
        std::string out;
        for (int i = 0; i < 24 && context.Rip; i++)
        {
            const void* at = reinterpret_cast<const void*>(context.Rip);   // (the program's own by its offset, others by their module too)
            out += ModuleOf(at) == ProgramModule() ? std::format(" +{:X}", context.Rip - ProgramBase()) : " " + CodeAddressName(at);
            DWORD64 imageBase = 0;
            RUNTIME_FUNCTION* entry = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr);
            if (!entry)
                break;
            void* handlerData = nullptr;
            DWORD64 frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, entry, &context, &handlerData, &frame, nullptr);
        }
        return out;
    }

    // ---- threads ----

    namespace
    {
        struct Start
        {
            void (*entry)(void*);
            void* parameter;
        };

        DWORD WINAPI ThreadMain(void* p)
        {
            const Start start = *static_cast<Start*>(p);
            delete static_cast<Start*>(p);
            start.entry(start.parameter);
            return 0;
        }
    }

    Thread StartThread(void (*entry)(void*), void* parameter, size_t stackSize, bool suspended)
    {
        auto* start = new Start{ entry, parameter };
        HANDLE handle = ::CreateThread(nullptr, stackSize, ThreadMain, start,
                                       STACK_SIZE_PARAM_IS_A_RESERVATION | (suspended ? CREATE_SUSPENDED : 0), nullptr);
        if (!handle)
            delete start;
        return handle;
    }

    Thread CurrentThread()
    {
        HANDLE self = nullptr;
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self, 0, FALSE, DUPLICATE_SAME_ACCESS);
        return self;
    }

    void Release(Thread thread)
    {
        if (thread)
            CloseHandle(thread);
    }

    bool Join(Thread thread, uint32_t timeoutMs)
    {
        return WaitForSingleObject(thread, timeoutMs == kForever ? INFINITE : DWORD(timeoutMs)) == WAIT_OBJECT_0;
    }

    int Suspend(Thread thread)
    {
        return int(::SuspendThread(thread));
    }

    int Resume(Thread thread)
    {
        return int(::ResumeThread(thread));
    }

    bool SetPriority(Thread thread, ThreadPriority priority)
    {
        const int host = priority == ThreadPriority::kTimeCritical ? THREAD_PRIORITY_TIME_CRITICAL
            : priority == ThreadPriority::kHighest                 ? THREAD_PRIORITY_HIGHEST
            : priority == ThreadPriority::kAboveNormal             ? THREAD_PRIORITY_ABOVE_NORMAL
            : priority == ThreadPriority::kBelowNormal             ? THREAD_PRIORITY_BELOW_NORMAL
                                                                   : THREAD_PRIORITY_NORMAL;
        return SetThreadPriority(thread, host) != FALSE;
    }
}
