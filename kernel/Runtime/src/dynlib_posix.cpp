// cb-unity: alone
// The POSIX implementation of core/dynlib.hpp (dlopen).
#ifndef _WIN32

#include <dlfcn.h>
#include <link.h>
#include <sys/mman.h>
#include <unistd.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <format>

#include "core/dynlib.hpp"
#include "core/fs.hpp"
#include "core/parts.hpp"

namespace cb {

DynLib DynLib::load(const std::filesystem::path& path) {
    std::error_code none;
    if (parts::is_inside(path) && !std::filesystem::exists(path, none)) {   // (a part of this program: it exports the part's functions)
        if (void* const program = ::dlopen(nullptr, RTLD_NOW)) return DynLib(program, path);
    }
    // RTLD_LOCAL: the library's symbols stay its own (as a DLL's do); RTLD_NOW: an unresolved symbol is an error here, not at the call.
    void* module = ::dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (module == nullptr) {
        const char* why = ::dlerror();
        std::error_code ec;
        const int code = std::filesystem::exists(path, ec) ? 0 : 2;
        const std::string what = std::string("cannot load: ") + (why != nullptr ? why : "unknown error");
        if (code == 2) throw NotFoundError(path, code, what);
        throw IoError(path, code, what);
    }
    return DynLib(module, path);
}

// The system's own copy of a library (the distribution's libcapstone.so.5 and the like), by the stem's usual names.
std::optional<DynLib> DynLib::load_from_system(std::string_view stem) {
    const std::string base = file_name_for(stem);   // libcapstone.so
    for (const std::string& name : {base, base + ".6", base + ".5", base + ".4", base + ".3", base + ".2", base + ".1"}) {
        if (void* module = ::dlopen(name.c_str(), RTLD_NOW | RTLD_LOCAL)) return DynLib(module, fs::from_text(name));
    }
    return std::nullopt;
}

DynLib::DynLib(DynLib&& other) noexcept : module_(other.module_), path_(std::move(other.path_)) { other.module_ = nullptr; }

DynLib& DynLib::operator=(DynLib&& other) noexcept {
    if (this != &other) {
        if (module_ != nullptr) ::dlclose(module_);
        module_ = other.module_;
        path_ = std::move(other.path_);
        other.module_ = nullptr;
    }
    return *this;
}

DynLib::~DynLib() {
    if (module_ != nullptr) ::dlclose(module_);
}

void* DynLib::address(const char* name) const {
    void* p = ::dlsym(module_, name);
    if (p == nullptr) throw NotFoundError(path_, 2, std::format("does not export '{}'", name));
    return p;
}

std::vector<std::span<const std::byte>> DynLib::parts_around(const void* inside) {
    struct Search {
        std::uintptr_t inside;
        std::vector<std::span<const std::byte>> parts;
    } search{reinterpret_cast<std::uintptr_t>(inside), {}};
    ::dl_iterate_phdr(
        [](dl_phdr_info* module, std::size_t, void* to) {
            auto& s = *static_cast<Search*>(to);
            std::vector<std::span<const std::byte>> parts;
            bool is_it = false;
            for (int i = 0; i < module->dlpi_phnum; ++i) {
                const auto& p = module->dlpi_phdr[i];
                if (p.p_type != PT_LOAD || (p.p_flags & PF_R) == 0) continue;
                const std::uintptr_t start = module->dlpi_addr + p.p_vaddr;
                is_it = is_it || (s.inside >= start && s.inside < start + p.p_memsz);
                parts.emplace_back(reinterpret_cast<const std::byte*>(start), p.p_memsz);
            }
            if (is_it) s.parts = std::move(parts);
            return is_it ? 1 : 0;
        },
        &search);
    return std::move(search.parts);
}

bool DynLib::redirect([[maybe_unused]] std::span<const Redirection> all) {
#ifdef __x86_64__
    // First every place may be written, then all are: nothing can fail in between. (The system maps a library's file as this process's own copy.)
    const auto protect = [page = static_cast<std::uintptr_t>(::sysconf(_SC_PAGESIZE))](const void* function, int how) {
        const std::uintptr_t at = reinterpret_cast<std::uintptr_t>(function), first = at / page * page;
        return ::mprotect(reinterpret_cast<void*>(first), (at + kJump + page - 1) / page * page - first, how) == 0;
    };
    std::size_t open = 0;
    while (open < all.size() && protect(all[open].function, PROT_READ | PROT_WRITE | PROT_EXEC)) ++open;
    const bool can = open == all.size();
    for (const Redirection& r : can ? all : all.first(0)) {
        std::array<std::byte, kJump> jump{std::byte{0xFF}, std::byte{0x25}};   // jmp [the 8 bytes behind it]
        std::memcpy(jump.data() + 6, &r.instead, sizeof r.instead);
        std::memcpy(r.function, jump.data(), jump.size());
    }
    while (open-- > 0) protect(all[open].function, PROT_READ | PROT_EXEC);
    return can;
#else
    return false;
#endif
}

}  // namespace cb

#endif  // !_WIN32
