// The Windows implementation of core/dynlib.hpp (LoadLibraryExW).
#ifdef _WIN32

#include <windows.h>

#include <array>
#include <cstring>
#include <format>

#include "core/dynlib.hpp"
#include "core/fs.hpp"
#include "core/parts.hpp"
#include "core/win.hpp"

namespace cb {

DynLib DynLib::load(const std::filesystem::path& path) {
    std::error_code ec;
    if (parts::is_inside(path) && !std::filesystem::exists(path, ec)) {   // (a part of this program: it exports the part's functions)
        HMODULE program = nullptr;
        if (GetModuleHandleExW(0, nullptr, &program)) return DynLib(program, path);
    }
    // LOAD_WITH_ALTERED_SEARCH_PATH: the DLL's own dependencies are looked for beside it.
    HMODULE module = LoadLibraryExW(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (module == nullptr) {
        const DWORD code = GetLastError();
        if (code == ERROR_MOD_NOT_FOUND || code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
            throw NotFoundError(path, static_cast<int>(code), "cannot load: " + win::error_message(code));
        throw IoError(path, static_cast<int>(code), "cannot load: " + win::error_message(code));
    }
    return DynLib(module, path);
}

std::optional<DynLib> DynLib::load_from_system(std::string_view) { return std::nullopt; }   // (Windows has no system folder of its own for these)

DynLib::DynLib(DynLib&& other) noexcept : module_(other.module_), path_(std::move(other.path_)) { other.module_ = nullptr; }

DynLib& DynLib::operator=(DynLib&& other) noexcept {
    if (this != &other) {
        if (module_ != nullptr) FreeLibrary(static_cast<HMODULE>(module_));
        module_ = other.module_;
        path_ = std::move(other.path_);
        other.module_ = nullptr;
    }
    return *this;
}

DynLib::~DynLib() {
    if (module_ != nullptr) FreeLibrary(static_cast<HMODULE>(module_));
}

void* DynLib::address(const char* name) const {
    FARPROC p = GetProcAddress(static_cast<HMODULE>(module_), name);
    if (p == nullptr)
        throw NotFoundError(path_, static_cast<int>(GetLastError()), std::format("does not export '{}'", name));
    return reinterpret_cast<void*>(p);
}

std::vector<std::span<const std::byte>> DynLib::parts_around(const void* inside) {
    std::vector<std::span<const std::byte>> parts;
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(inside), &module)) return parts;
    MEMORY_BASIC_INFORMATION region{};
    for (const auto* at = reinterpret_cast<const std::byte*>(module); VirtualQuery(at, &region, sizeof region) != 0 && region.AllocationBase == module; at += region.RegionSize)
        if (region.State == MEM_COMMIT && (region.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0) parts.emplace_back(static_cast<const std::byte*>(region.BaseAddress), region.RegionSize);
    return parts;
}

bool DynLib::redirect([[maybe_unused]] std::span<const Redirection> all) {
#ifdef _M_X64
    // First every place may be written, then all are: nothing can fail in between. (WRITECOPY: the process gets a page of its own.)
    std::vector<DWORD> was(all.size());
    std::size_t open = 0;
    while (open < all.size() && VirtualProtect(all[open].function, kJump, PAGE_EXECUTE_WRITECOPY, &was[open])) ++open;
    const bool can = open == all.size();
    for (const Redirection& r : can ? all : all.first(0)) {
        std::array<std::byte, kJump> jump{std::byte{0xFF}, std::byte{0x25}};   // jmp [the 8 bytes behind it]
        std::memcpy(jump.data() + 6, &r.instead, sizeof r.instead);
        std::memcpy(r.function, jump.data(), jump.size());
    }
    while (open-- > 0) {   // (from the last to the first: two may lie in one page)
        DWORD now = 0;
        VirtualProtect(all[open].function, kJump, was[open], &now);
        FlushInstructionCache(GetCurrentProcess(), all[open].function, kJump);
    }
    return can;
#else
    return false;
#endif
}

}  // namespace cb

#endif  // _WIN32
