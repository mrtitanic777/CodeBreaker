#include "toolchain/scratch.hpp"

#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include "core/file_lock.hpp"

namespace cb::toolchain {

namespace stdfs = std::filesystem;

namespace {

// The folder this program holds until it ends: "bodyverify", or, while another running program has that one, "bodyverify-2", -3, ...
// (Two programs that judged the same module at once wrote the same files, and one of them stopped.)
stdfs::path claimed_scratch(const stdfs::path& parent) {
    static std::mutex guard;
    static std::map<stdfs::path, std::pair<file_lock::FileLock, stdfs::path>> held;
    std::lock_guard hold(guard);
    if (const auto it = held.find(parent); it != held.end()) return it->second.second;
    constexpr int kMost = 64;
    for (int n = 1; n <= kMost; ++n) {
        const std::string name = n == 1 ? "bodyverify" : "bodyverify-" + std::to_string(n);
        if (std::optional<file_lock::FileLock> lock = file_lock::try_acquire(parent / (name + ".lock")))
            return held.emplace(parent, std::pair{std::move(*lock), parent / name}).first->second.second;
    }
    return parent / "bodyverify";
}

}  // namespace

stdfs::path scratch_dir(std::span<const std::string_view> parts) {
    stdfs::path p = claimed_scratch(stdfs::temp_directory_path() / "codebreaker");
    for (const std::string_view part : parts) p /= std::string(part);
    return p;
}

}  // namespace cb::toolchain
