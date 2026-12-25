#include "core/unicorn_api.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <format>
#include <mutex>
#include <optional>
#include <utility>

#include "core/env.hpp"
#include "core/fs.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace cb::emu::unicorn {

namespace {

#ifdef _WIN32
// A write by Unicorn's code, or by the C runtime's memcpy it calls, to a page reserved as executable and not committed: commit up to Unicorn's 4 MB, no further than
// the reservation goes. Anything else is left to the next handler.
LONG CALLBACK commit_within_reservation(EXCEPTION_POINTERS* info) {
    const EXCEPTION_RECORD& record = *info->ExceptionRecord;
    if (record.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || record.NumberParameters < 2 || record.ExceptionInformation[0] != 1)
        return EXCEPTION_CONTINUE_SEARCH;
    MEMORY_BASIC_INFORMATION region{};
    if (VirtualQuery(reinterpret_cast<const void*>(record.ExceptionInformation[1]), &region, sizeof region) == 0 ||
        region.State != MEM_RESERVE || region.AllocationProtect != PAGE_EXECUTE_READWRITE)
        return EXCEPTION_CONTINUE_SEARCH;
    HMODULE writer = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            static_cast<LPCWSTR>(record.ExceptionAddress), &writer) ||
        (GetProcAddress(writer, "uc_open") == nullptr && GetProcAddress(writer, "memcpy") == nullptr))
        return EXCEPTION_CONTINUE_SEARCH;
    constexpr std::size_t kUnicornStep = 0x400000;
    const std::size_t size = region.RegionSize < kUnicornStep ? region.RegionSize : kUnicornStep;
    return VirtualAlloc(region.BaseAddress, size, MEM_COMMIT, PAGE_EXECUTE_READWRITE) ? EXCEPTION_CONTINUE_EXECUTION
                                                                                       : EXCEPTION_CONTINUE_SEARCH;
}

// Unicorn 2.1.4 on Windows gives each machine a page of its own: a stub at its start, registered as a vectored exception handler (at
// the end of the list), that calls Unicorn's handler with the machine. uc_close removes the handler and frees the page at once -- but
// every exception on any thread (a C++ throw is one) calls every vectored handler, and a thread the dispatcher has already sent to that
// stub then runs freed memory: the process dies with an access violation, executing the page's first byte, with nothing said (a check
// of a large module, whose judging threads open and close machines while others throw, did so now and then). So Unicorn's freeing of
// such a page is held back: the stub is made to return at once ("not mine", EXCEPTION_CONTINUE_SEARCH), and the page is freed only
// once it has been retired for kRetiredFor, long past any dispatch that could have seen the handler.
using VirtualFreeFn = BOOL(WINAPI*)(LPVOID, SIZE_T, DWORD);
VirtualFreeFn g_virtual_free = nullptr;
constexpr std::chrono::seconds kRetiredFor{5};
constexpr std::size_t kHandlerPage = 0x1000;
constexpr std::size_t kHandlerData = 0x800;   // (where the stub's `mov rax, imm64` points: the machine and Unicorn's handler)

bool is_handler_page(void* page) {
    MEMORY_BASIC_INFORMATION region{};
    if (VirtualQuery(page, &region, sizeof region) == 0 || region.AllocationBase != page || region.RegionSize != kHandlerPage ||
        region.State != MEM_COMMIT || region.Protect != PAGE_EXECUTE_READWRITE)
        return false;
    const auto* bytes = static_cast<const unsigned char*>(page);
    std::uint64_t data = 0;
    std::memcpy(&data, bytes + 2, sizeof data);
    return bytes[0] == 0x48 && bytes[1] == 0xb8 && data == reinterpret_cast<std::uintptr_t>(page) + kHandlerData;
}

BOOL WINAPI held_virtual_free(LPVOID address, SIZE_T size, DWORD type) {
    if (address == nullptr || size != 0 || type != MEM_RELEASE || !is_handler_page(address)) return g_virtual_free(address, size, type);
    static constexpr unsigned char kReturnAtOnce[] = {0x31, 0xc0, 0xc3};   // xor eax, eax; ret
    std::memcpy(address, kReturnAtOnce, sizeof kReturnAtOnce);
    FlushInstructionCache(GetCurrentProcess(), address, sizeof kReturnAtOnce);
    static std::mutex lock;
    static std::deque<std::pair<std::chrono::steady_clock::time_point, void*>> retired;
    const auto now = std::chrono::steady_clock::now();
    const std::lock_guard hold(lock);
    while (!retired.empty() && now - retired.front().first >= kRetiredFor) {
        g_virtual_free(retired.front().second, 0, MEM_RELEASE);
        retired.pop_front();
    }
    retired.emplace_back(now, address);
    return TRUE;
}

// Unicorn's import of VirtualFree pointed at held_virtual_free (its import table in its own image: nothing else is touched).
void hold_handler_pages(HMODULE unicorn) {
    const auto* base = reinterpret_cast<const unsigned char*>(unicorn);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (imports.VirtualAddress == 0) return;
    for (auto* d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress); d->Name != 0; ++d) {
        if (_stricmp(reinterpret_cast<const char*>(base + d->Name), "kernel32.dll") != 0 || d->OriginalFirstThunk == 0) continue;
        const auto* names = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(const_cast<unsigned char*>(base) + d->FirstThunk);
        for (; names->u1.AddressOfData != 0; ++names, ++slots) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            const auto* by_name = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(by_name->Name), "VirtualFree") != 0) continue;
            DWORD was = 0;
            if (!VirtualProtect(&slots->u1.Function, sizeof slots->u1.Function, PAGE_READWRITE, &was)) return;
            g_virtual_free = reinterpret_cast<VirtualFreeFn>(slots->u1.Function);
            slots->u1.Function = reinterpret_cast<ULONG_PTR>(&held_virtual_free);
            VirtualProtect(&slots->u1.Function, sizeof slots->u1.Function, was, &was);
            return;
        }
    }
}
#endif

// Unicorn's global state (the translator's code buffer, the exception-handling page) is touched by opening and closing an engine and by
// mapping memory into one, and the gate runs machines on several threads: these calls, in the table callers get, hold one lock around the
// library's own function. The lock guards the library, not any engine, so it is the library's, not a cache.
std::mutex g_global_state;
const Api* g_library = nullptr;   // the library's own functions, set once by Loaded

// Unicorn opens a 32-bit x86 machine with a 32-bit stack but describes SS as a 16-bit one, and works the stack's size out of that description
// again at every load of any segment register: after `push ds / pop es`, or LES, every push wrote at SP, not ESP. SS is described as what it is
// here: loaded from a descriptor of a flat 32-bit stack, then given its selector of 0 back by a load in real mode, which leaves the rest of the
// description alone. Everything a caller can read is as the library left it.
uc_err describe_flat_stack(uc_engine* uc) {
    const Api& lib = *g_library;
    constexpr std::uint64_t kPage = 0x1000;
    constexpr std::uint16_t kSelector = 8;
    constexpr std::uint8_t kPageBytes[] = {0,    0,    0, 0, 0,    0,    0,    0,        // no descriptor
                                           0xFF, 0xFF, 0, 0, 0, 0x93, 0xCF, 0,           // data, written to, 4 GB, 32-bit
                                           0x8E, 0xD0, 0x90};                            // mov ss, ax; nop
    constexpr std::uint64_t kCode = kPage + 16, kEnd = kPage + sizeof kPageBytes;
    std::uint64_t cr0 = 0, real = 0;
    const std::uint32_t zero = 0;
    uc_x86_mmr before{}, table{};
    table.base = kPage;
    table.limit = 15;
    uc_err e = lib.uc_mem_map(uc, kPage, 0x1000, UC_PROT_ALL);
    const auto then = [&](uc_err next) { if (e == UC_ERR_OK) e = next; };
    if (e != UC_ERR_OK) return e;
    then(lib.uc_mem_write(uc, kPage, kPageBytes, sizeof kPageBytes));
    then(lib.uc_reg_read(uc, UC_X86_REG_GDTR, &before));
    then(lib.uc_reg_read(uc, UC_X86_REG_CR0, &cr0));
    then(lib.uc_reg_write(uc, UC_X86_REG_GDTR, &table));
    if (e == UC_ERR_OK) e = lib.uc_reg_write(uc, UC_X86_REG_SS, &kSelector);
    real = cr0 & ~std::uint64_t{1};
    then(lib.uc_reg_write(uc, UC_X86_REG_CR0, &real));
    if (e == UC_ERR_OK) e = lib.uc_emu_start(uc, kCode, kEnd, 0, 0);
    then(lib.uc_reg_write(uc, UC_X86_REG_CR0, &cr0));
    then(lib.uc_reg_write(uc, UC_X86_REG_GDTR, &before));
    then(lib.uc_reg_write(uc, UC_X86_REG_EIP, &zero));
    then(lib.uc_mem_unmap(uc, kPage, 0x1000));
    return e;
}

uc_err locked_uc_open(uc_arch arch, uc_mode mode, uc_engine** uc) {
    const std::lock_guard<std::mutex> hold(g_global_state);
    uc_err e = g_library->uc_open(arch, mode, uc);
    if (e != UC_ERR_OK || arch != UC_ARCH_X86 || mode != UC_MODE_32) return e;
    e = describe_flat_stack(*uc);
    if (e != UC_ERR_OK) g_library->uc_close(*uc);
    return e;
}
uc_err locked_uc_close(uc_engine* uc) {
    const std::lock_guard<std::mutex> hold(g_global_state);
    return g_library->uc_close(uc);
}
uc_err locked_uc_mem_map(uc_engine* uc, std::uint64_t address, std::uint64_t size, std::uint32_t perms) {
    const std::lock_guard<std::mutex> hold(g_global_state);
    return g_library->uc_mem_map(uc, address, size, perms);
}
uc_err locked_uc_mem_map_ptr(uc_engine* uc, std::uint64_t address, std::uint64_t size, std::uint32_t perms, void* ptr) {
    const std::lock_guard<std::mutex> hold(g_global_state);
    return g_library->uc_mem_map_ptr(uc, address, size, perms, ptr);
}
uc_err locked_uc_mem_unmap(uc_engine* uc, std::uint64_t address, std::uint64_t size) {
    const std::lock_guard<std::mutex> hold(g_global_state);
    return g_library->uc_mem_unmap(uc, address, size);
}

const Api& (*g_own)() = nullptr;   // (offer_own)

// The one Unicorn every caller runs on: CB_UNICORN_DLL when it names one, else the copy beside the program
// (libunicorn.so off Windows).
DynLib open_library() {
    if (const auto path = env::get("CB_UNICORN_DLL"); path && !path->empty()) return DynLib::load(fs::from_text(*path));
    return DynLib::load_beside_exe("unicorn.dll");
}

// The library and its tables, built together on first use. They live to the end of the program: unloading an
// emulator library while another thread might still call into it is never worth the tidiness.
struct Loaded {
    std::optional<DynLib> lib;   // none: the table is CodeBreaker's own
    Api raw;   // the library's own functions
    Api api;   // the same, but with the five calls above in place of the library's (the table callers get)
    Loaded() {
        const bool without = env::get("CB_UNICORN_DLL").value_or("") == "none";
        try {
            if (!without) lib.emplace(open_library());
        } catch (const Error&) {
            if (g_own == nullptr || !env::get("CB_UNICORN_DLL").value_or("").empty()) throw;   // (one that was asked for by name is not replaced in silence)
        }
        if (!lib) {
            if (g_own == nullptr) throw NotFoundError("unicorn.dll", 0);
            api = g_own();
            return;
        }
#define CB_X(name) raw.name = lib->function<decltype(&::name)>(#name);
        CB_UNICORN_FUNCTIONS(CB_X)
#undef CB_X
        g_library = &raw;
        api = raw;
        api.uc_open = &locked_uc_open;
        api.uc_close = &locked_uc_close;
        api.uc_mem_map = &locked_uc_mem_map;
        api.uc_mem_map_ptr = &locked_uc_mem_map_ptr;
        api.uc_mem_unmap = &locked_uc_mem_unmap;
        commit_code_buffer_to_its_end();
#ifdef _WIN32
        HMODULE unicorn = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(raw.uc_open), &unicorn))
            hold_handler_pages(unicorn);
#endif
    }
};

const Loaded& loaded() {
    // (never destroyed: thread-local objects of other threads and of main may close their handles through it after
    // the static destructors have run, on the standard libraries that order them so)
    static const Loaded& instance = *new Loaded;
    return instance;
}

}  // namespace

const Api& api() { return loaded().api; }
void offer_own(const Api& (*table)()) { g_own = table; }
bool is_own() { return !loaded().lib; }
const DynLib& library() {
    if (is_own()) throw NotFoundError("unicorn.dll", 0);
    return *loaded().lib;
}

void commit_code_buffer_to_its_end() {
#ifdef _WIN32
    static std::once_flag once;
    std::call_once(once, [] { AddVectoredExceptionHandler(1, commit_within_reservation); });
#endif
}

void check(uc_err code, std::string_view what) {
    if (code == UC_ERR_OK) return;
    throw EmulationError(std::format("{}: {} (unicorn error {})", what, api().uc_strerror(code), static_cast<int>(code)));
}

Handle::Handle(uc_arch arch, uc_mode mode) { check(api().uc_open(arch, mode, &engine_), "uc_open"); }
Handle::~Handle() { api().uc_close(engine_); }

std::string version_string() {
    unsigned major = 0, minor = 0;
    api().uc_version(&major, &minor);
    return std::format("{}.{}", major, minor);
}

}  // namespace cb::emu::unicorn
