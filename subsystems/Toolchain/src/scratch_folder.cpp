#include "toolchain/scratch_folder.hpp"

#include <chrono>
#include <functional>
#include <string>
#include <system_error>
#include <utility>

#include "core/error.hpp"
#include "core/fs.hpp"

namespace cb::toolchain {

namespace stdfs = std::filesystem;

namespace {

constexpr int kMost = 64;

stdfs::path with_ending(const stdfs::path& folder, const char* ending) {
    stdfs::path out = folder;
    out += ending;
    return out;
}

stdfs::path numbered(const stdfs::path& parent, int n) { return parent / (n == 1 ? std::string("bodyverify") : "bodyverify-" + std::to_string(n)); }
stdfs::path lock_of(const stdfs::path& folder) { return with_ending(folder, ".lock"); }
stdfs::path aside_of(const stdfs::path& folder) { return with_ending(folder, ".old"); }
stdfs::path mark_of(const stdfs::path& folder) { return folder / "kept.txt"; }

bool is_there(const stdfs::path& p) {
    std::error_code ec;
    return stdfs::exists(stdfs::symlink_status(p, ec));
}

// Deletes the folder and what is in it, as long as `goes_on` says so. What a program still has open stays, for the next one.
void clear(const stdfs::path& folder, const std::function<bool()>& goes_on) {
    if (!fs::is_link(folder)) fs::remove_tree_while(folder, goes_on);
}

}  // namespace

ScratchFolder::ScratchFolder(stdfs::path parent, bool keeps) : parent_(std::move(parent)), keeps_(keeps) {
    for (int n = 1; n <= kMost && !lock_; ++n) {
        const stdfs::path folder = numbered(parent_, n);
        if (!keeps_ && is_there(mark_of(folder))) continue;
        std::optional<file_lock::FileLock> lock = file_lock::try_acquire(lock_of(folder));
        if (!lock || (!keeps_ && is_there(mark_of(folder)))) continue;      // (marked by the one that held it until now)
        lock_ = std::move(lock);
        number_ = n;
        folder_ = folder;
    }
    if (!lock_) {
        folder_ = parent_ / "bodyverify-shared";        // (none of the numbered ones: their holders delete those when they end)
        return;
    }
    if (fs::is_link(parent_)) return;
    if (!is_there(mark_of(folder_))) put_aside();
    if (keeps_) fs::write_text(mark_of(folder_), "CB_BUILD_FILES kept these files. No program uses or empties this folder until it is deleted.\n");
    clearing_ = std::jthread([this](const std::stop_token& stop) { clear_leftovers(stop); });
}

ScratchFolder::~ScratchFolder() {
    clearing_.request_stop();
    if (clearing_.joinable()) clearing_.join();
    if (lock_ && !keeps_ && !fs::is_link(parent_)) clear(folder_, [] { return true; });
}

void ScratchFolder::finish_clearing() {
    if (clearing_.joinable()) clearing_.join();
}

// A new name takes no time, however much is in the folder.
void ScratchFolder::put_aside() const {
    if (!is_there(folder_) || fs::is_link(folder_)) return;
    const stdfs::path aside = aside_of(folder_);
    if (!fs::is_link(aside)) {
        std::error_code ec;
        stdfs::create_directories(aside, ec);
        int n = 1;
        while (is_there(aside / std::to_string(n))) ++n;
        stdfs::rename(folder_, aside / std::to_string(n), ec);
        if (!ec) return;
    }
    // (a program that is still running has one of its files open)
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    clear(folder_, [end] { return std::chrono::steady_clock::now() < end; });
}

void ScratchFolder::clear_leftovers(const std::stop_token& stop) const {
    const auto goes_on = [&stop] { return !stop.stop_requested(); };
    clear(aside_of(folder_), goes_on);
    for (int n = 1; n <= kMost && goes_on(); ++n) {
        const stdfs::path folder = numbered(parent_, n);
        if (n == number_ || (!is_there(folder) && !is_there(aside_of(folder)))) continue;
        try {
            const std::optional<file_lock::FileLock> lock = file_lock::try_acquire(lock_of(folder));
            if (!lock) continue;
            if (!is_there(mark_of(folder))) clear(folder, goes_on);
            clear(aside_of(folder), goes_on);
        } catch (const Error&) {   // (its lock file cannot be opened: not ours to clear)
        }
    }
}

}  // namespace cb::toolchain
