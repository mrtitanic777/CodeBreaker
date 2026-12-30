#include "toolchain/scratch.hpp"

#include <map>
#include <mutex>
#include <string>

#include "core/env.hpp"
#include "toolchain/scratch_folder.hpp"

namespace cb::toolchain {

namespace stdfs = std::filesystem;

stdfs::path scratch_dir(std::span<const std::string_view> parts) {
    static std::mutex guard;
    static std::map<stdfs::path, ScratchFolder> held;       // (by the folder for temporary files: a test has one of its own)
    const stdfs::path parent = stdfs::temp_directory_path() / "codebreaker";
    stdfs::path p;
    {
        const std::lock_guard hold(guard);
        p = held.try_emplace(parent, parent, env::flag("CB_BUILD_FILES")).first->second.path();
    }
    for (const std::string_view part : parts) p /= std::string(part);
    return p;
}

}  // namespace cb::toolchain
