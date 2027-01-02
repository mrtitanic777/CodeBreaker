#include "core/unicorn_api.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/x87_remainder.hpp"

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <unicorn/x86.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#ifdef _WIN32
#include <windows.h>
#endif

namespace cb::emu::unicorn {

namespace {

#ifdef _WIN32
// A read or write by Unicorn's code, or by the C runtime's memcpy it calls, to a page reserved as executable and not committed: commit up to Unicorn's 4 MB, no further than
// the reservation goes. Anything else is left to the next handler.
LONG CALLBACK commit_within_reservation(EXCEPTION_POINTERS* info) {
    const EXCEPTION_RECORD& record = *info->ExceptionRecord;
    if (record.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || record.NumberParameters < 2 || record.ExceptionInformation[0] > 1)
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

// Unicorn 2.1.4 on Windows registers a vectored exception handler for each machine: a stub on a page of the machine's own that calls
// Unicorn's handler with the machine, whose one work is what commit_within_reservation does for every machine. uc_close removes the handler
// and frees the page and the machine at once -- but every exception on any thread (a C++ throw is one) calls every vectored handler, and a
// thread the dispatcher has already sent to that stub then runs, or reads, freed memory: the process dies with an access violation and
// nothing said. (Holding the pages back for a while, as this did before, left the moment in which the stub was rewritten and the freed
// machine.) So Unicorn registers none: the two calls are answered here, and nothing of a machine is reached from another thread's exception.
PVOID WINAPI register_no_handler(ULONG, PVECTORED_EXCEPTION_HANDLER handler) { return reinterpret_cast<PVOID>(handler); }
ULONG WINAPI remove_no_handler(PVOID) { return 1; }

// `module`'s import of kernel32's `name` pointed at `function` (its import table in its own image: nothing else is touched).
void point_import(HMODULE module, const char* name, ULONG_PTR function) {
    const auto* base = reinterpret_cast<const unsigned char*>(module);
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
            if (std::strcmp(reinterpret_cast<const char*>(by_name->Name), name) != 0) continue;
            DWORD was = 0;
            if (!VirtualProtect(&slots->u1.Function, sizeof slots->u1.Function, PAGE_READWRITE, &was)) return;
            slots->u1.Function = function;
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

uc_err locked_uc_mem_protect(uc_engine* uc, std::uint64_t address, std::uint64_t size, std::uint32_t perms) {
    const std::lock_guard<std::mutex> hold(g_global_state);
    return g_library->uc_mem_protect(uc, address, size, perms);
}

// Unicorn computes FPREM and FPREM1 in `double` and subtracts a rounded product: fmod came out wrong, and a remainder of more than 53 bits always. x87_remainder.hpp's take their
// place. The library keeps its helper functions in a table, each function's address in front of the address of its name; that is how the two are found.
thread_local uc_engine* t_running = nullptr;   // the machine this thread is running: a helper is told only of the processor inside it

uc_err noting_uc_emu_start(uc_engine* uc, std::uint64_t begin, std::uint64_t until, std::uint64_t timeout, std::size_t count) {
    uc_engine* const before = std::exchange(t_running, uc);   // (a hook may run another machine)
    const uc_err e = g_library->uc_emu_start(uc, begin, until, timeout, count);
    t_running = before;
    return e;
}

template <x87::Remainder (*kFunction)(const x87::Extended&, const x87::Extended&)>
void remainder_helper(void*) {
    const Api& lib = *g_library;
    x87::Extended x{}, y{};
    std::uint16_t status = 0;
    lib.uc_reg_read(t_running, UC_X86_REG_ST0, x.data());
    lib.uc_reg_read(t_running, UC_X86_REG_ST1, y.data());
    lib.uc_reg_read(t_running, UC_X86_REG_FPSW, &status);
    const x87::Remainder r = kFunction(x, y);
    status = static_cast<std::uint16_t>((status & ~x87::kConditionBits) | (r.status & x87::kConditionBits));   // (as Unicorn's other instructions, it raises no exception)
    lib.uc_reg_write(t_running, UC_X86_REG_ST0, r.value.data());
    lib.uc_reg_write(t_running, UC_X86_REG_FPSW, &status);
}

// What the two functions begin with in the Unicorn 2.1.4 that CodeBreaker brings for Windows (thirdparty/Bundled/bin): over anything else no jump is written.
// (mov rax, rsp / mov [rax+18h], rsi / push rdi / sub rsp, 80h: whole instructions, and more bytes than a jump has.)
constexpr std::array<std::uint8_t, 15> kBeginning{0x48, 0x8B, 0xC4, 0x48, 0x89, 0x70, 0x18, 0x57, 0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00};
static_assert(kBeginning.size() >= DynLib::kJump);
// (off Windows the system's own Unicorn: GCC and Clang begin every function that is called through a table with endbr64)
constexpr std::array<std::uint8_t, 4> kBranchTarget{0xF3, 0x0F, 0x1E, 0xFA};

// The helper of that name in the library's table, or null when it is not there once and in the library itself.
void* helper_called(const std::vector<std::span<const std::byte>>& parts, std::string_view name) {
    const std::string text = '\0' + std::string(name) + '\0';
    const auto each = [&](std::string_view bytes, const auto& found) {
        for (const auto part : parts) {
            const std::string_view all(reinterpret_cast<const char*>(part.data()), part.size());
            for (std::size_t at = all.find(bytes); at != std::string_view::npos; at = all.find(bytes, at + 1)) found(all.data() + at);
        }
    };
    void* helper = nullptr;
    int count = 0;
    each(text, [&](const char* at) {
        const char* const its_name = at + 1;
        each({reinterpret_cast<const char*>(&its_name), sizeof its_name}, [&](const char* entry) {
            std::memcpy(&helper, entry - sizeof helper, sizeof helper);
            ++count;
        });
    });
    const auto holds = [&](std::span<const std::byte> part) {
        const auto at = reinterpret_cast<std::uintptr_t>(helper), start = reinterpret_cast<std::uintptr_t>(part.data());
        return at >= start && at - start < part.size() && part.size() - (at - start) >= kBeginning.size();
    };
    return count == 1 && std::any_of(parts.begin(), parts.end(), holds) ? helper : nullptr;
}

// Both functions are ours from now on, and the answer is empty; or neither is, and it says why.
std::string correct_remainders() {
    const auto parts = DynLib::parts_around(reinterpret_cast<const void*>(g_library->uc_open));
    const std::array<std::pair<const char*, const void*>, 2> ours{{{"fprem", reinterpret_cast<const void*>(&remainder_helper<x87::truncated_remainder>)},
                                                                  {"fprem1", reinterpret_cast<const void*>(&remainder_helper<x87::nearest_remainder>)}}};
    std::vector<DynLib::Redirection> all;
    for (const auto& [name, function] : ours) {
        void* const helper = helper_called(parts, name);
        if (helper == nullptr) return std::format("its function {} was not found", name);
        if (std::memcmp(helper, kBeginning.data(), kBeginning.size()) != 0 && (sys::kWindows || std::memcmp(helper, kBranchTarget.data(), kBranchTarget.size()) != 0)) {
            std::string bytes;
            for (std::size_t i = 0; i < kBeginning.size(); ++i) bytes += std::format(" {:02x}", static_cast<const std::uint8_t*>(helper)[i]);
            return std::format("its function {} begins with other bytes than expected:{}", name, bytes);
        }
        all.push_back({helper, function});
    }
    return DynLib::redirect(all) ? std::string() : "its functions could not be changed in memory";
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
    Api api;   // the same, but with the calls above in place of the library's (the table callers get)
    std::string remainders;   // why FPREM and FPREM1 are Unicorn's own; empty: they are ours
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
        api.uc_mem_protect = &locked_uc_mem_protect;
        api.uc_emu_start = &noting_uc_emu_start;
        remainders = correct_remainders();
        if (!remainders.empty())
            std::fprintf(stderr, "unicorn: %s. The remainders of FPREM and FPREM1 are Unicorn's own, which are often wrong in their last digits.\n", remainders.c_str());
        commit_code_buffer_to_its_end();
#ifdef _WIN32
        HMODULE unicorn = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(raw.uc_open), &unicorn)) {
            point_import(unicorn, "AddVectoredExceptionHandler", reinterpret_cast<ULONG_PTR>(&register_no_handler));
            point_import(unicorn, "RemoveVectoredExceptionHandler", reinterpret_cast<ULONG_PTR>(&remove_no_handler));
        }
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
const std::string& remainders_not_corrected() { return loaded().remainders; }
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
