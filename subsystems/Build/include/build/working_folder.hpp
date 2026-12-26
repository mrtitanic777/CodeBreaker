// build/working_folder.hpp -- the folder a build or a match works in, held by one run at a time.
#pragma once

#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "base/cache.hpp"
#include "core/file_lock.hpp"
#include "core/fs.hpp"

namespace cb::build {

// The folder one run (a build, a match) works in, its own until the run is over. It is named after the module, so two programs of one name
// built at once (LINK 5.10 and LINK 5.60, both link.exe) wrote over each other's functions: 348 of 5.60's 905 were lost so. The second to
// come works in a folder that its contents name as well, and a third on the same contents waits. A build that starts over keeps its folder.
class WorkingFolder {
public:
    WorkingFolder(const std::filesystem::path& named, const std::filesystem::path& module, const std::function<void(std::string_view)>& log)
        : key_(fs::to_text(named) + "|" + fs::to_text(module)) {
        if (const auto held = mine().find(key_); held != mine().end()) {
            path_ = held->second;
            return;
        }
        std::error_code ec;
        std::filesystem::create_directories(named.parent_path(), ec);
        path_ = named;
        if (std::optional<file_lock::FileLock> got = file_lock::try_acquire(lock_file(path_))) {
            lock_ = std::move(*got);
        } else {
            path_ += "-" + base::cache::key({fs::read_file(module)}).substr(0, 12);
            const std::string name = fs::to_text(named.filename());
            if (std::optional<file_lock::FileLock> own = file_lock::acquire(lock_file(path_), [&](const std::string& holder) {
                    if (log) log(std::format("{}: waiting for another run on the same file ({})", name, holder));
                }))
                lock_ = std::move(*own);
        }
        mine().emplace(key_, path_);
        holds_ = true;
    }
    ~WorkingFolder() {
        if (holds_) mine().erase(key_);
    }
    WorkingFolder(const WorkingFolder&) = delete;
    WorkingFolder& operator=(const WorkingFolder&) = delete;
    const std::filesystem::path& path() const { return path_; }

private:
    static std::filesystem::path lock_file(const std::filesystem::path& folder) { return std::filesystem::path(folder) += ".lock"; }
    // (the runs this thread is in, by folder and module)
    static std::map<std::string, std::filesystem::path>& mine() {
        thread_local std::map<std::string, std::filesystem::path> folders;
        return folders;
    }
    std::string key_;
    std::filesystem::path path_;
    file_lock::FileLock lock_;
    bool holds_ = false;
};

}  // namespace cb::build
