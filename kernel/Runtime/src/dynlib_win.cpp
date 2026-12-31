// The Windows implementation of core/dynlib.hpp (LoadLibraryExW).
#ifdef _WIN32

#include <windows.h>

#include <array>
#include <cstring>
#include <format>

#include "core/dynlib.hpp"
#include "core/fs.hpp"
#include "core/win.hpp"

namespace cb {

DynLib DynLib::load(const std::filesystem::path& path) {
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

bool DynLib::redirect([[maybe_unused]] void* old_one, [[maybe_unused]] const void* new_one) {
#ifdef _M_X64
    std::array<std::byte, 14> jump{std::byte{0xFF}, std::byte{0x25}};   // jmp [the 8 bytes behind it]
    std::memcpy(jump.data() + 6, &new_one, sizeof new_one);
    DWORD was = 0;
    if (!VirtualProtect(old_one, jump.size(), PAGE_EXECUTE_READWRITE, &was)) return false;
    std::memcpy(old_one, jump.data(), jump.size());
    VirtualProtect(old_one, jump.size(), was, &was);
    FlushInstructionCache(GetCurrentProcess(), old_one, jump.size());
    return true;
#else
    return false;
#endif
}

}  // namespace cb

#endif  // _WIN32
