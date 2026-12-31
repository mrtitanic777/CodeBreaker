// core/dynlib.hpp -- loading a prebuilt DLL and finding its functions.
//
// CodeBreaker ships `unicorn.dll` beside codebreaker.exe (docs/development/cpp-guide.md
// section 16, decision 1; the files and their licences are listed in thirdparty/Bundled/README.md).
// Nothing is read from an interpreter's package folders. `DynLib` is the loader an API module (unicorn_api.hpp)
// uses: it finds the DLL in a fixed list of places, loads it once, and hands out
// typed function pointers.
#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"

namespace cb {

class DynLib {
public:
    // Load the DLL named `file_name` ("unicorn.dll") from the first place that has it: the directory of the
    // running executable, its `third_party/bin` subfolder, the CB_THIRD_PARTY_BIN environment variable's
    // directory. Throws NotFoundError naming the places searched, or IoError if the DLL exists but will not load.
    static DynLib load_beside_exe(std::string_view file_name);
    // Load a DLL by full path.
    static DynLib load(const std::filesystem::path& path);
    // The platform's file name for a library named by its stem ("capstone": capstone.dll, libcapstone.so).
    static std::string file_name_for(std::string_view stem);

    DynLib(DynLib&&) noexcept;
    DynLib& operator=(DynLib&&) noexcept;
    DynLib(const DynLib&) = delete;
    DynLib& operator=(const DynLib&) = delete;
    ~DynLib();

    const std::filesystem::path& path() const { return path_; }

    // The function called `name`, as `Fn` (a function-pointer type). Throws NotFoundError if the DLL does not
    // export it: a DLL older than the API table is a clear error at load, not a crash at the call.
    template <class Fn>
    Fn function(const char* name) const {
        return reinterpret_cast<Fn>(address(name));
    }

    // The parts of the module that `inside` is an address of, as they are in memory (those that can be read).
    static std::vector<std::span<const std::byte>> parts_around(const void* inside);
    // Every call of `function`, whoever makes it, goes to `instead` from now on: a jump of kJump bytes is written over its beginning, in this process's own copy of the module; the file and other
    // processes keep theirs. All of them, or none and false: another processor than x64, memory that stays read-only. No thread may be in such a function, nor on the way to it.
    struct Redirection {
        void* function;
        const void* instead;
    };
    static constexpr std::size_t kJump = 14;
    static bool redirect(std::span<const Redirection> all);

    // The places load_beside_exe looks, in order (for messages and tests).
    static std::vector<std::filesystem::path> search_dirs();

private:
    // The system's own copy of the library (POSIX: found by the dynamic linker; Windows: none).
    static std::optional<DynLib> load_from_system(std::string_view stem);
    DynLib(void* module, std::filesystem::path path) : module_(module), path_(std::move(path)) {}
    void* address(const char* name) const;
    void* module_ = nullptr;
    std::filesystem::path path_;
};

}  // namespace cb
