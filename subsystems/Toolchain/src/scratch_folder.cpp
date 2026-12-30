#include "toolchain/scratch_folder.hpp"

#include <atomic>
#include <chrono>
#include <exception>
#include <functional>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

#include "core/error.hpp"
#include "core/file_lock.hpp"
#include "core/fs.hpp"
#include "core/sys.hpp"

namespace cb::toolchain {

namespace stdfs = std::filesystem;

namespace {

constexpr int kMost = 64;

// Whether nobody may wait for a thread's end where this code is in a library (cbsdk.dll, libcbsdk.so), whose variables end when it is unloaded.
// Windows: they end under the loader's lock, which a thread needs to end, and the thread may be the very one that unloads the DLL. It is left to
// itself, which is safe because the UCRT's _beginthreadex, which std::thread of Visual C++ starts it with, holds the DLL until the thread's end.
// (MinGW's std::thread does not hold it.) Elsewhere nothing holds the library when a host calls dlclose, but a thread ends without the loader's
// lock: there it is waited for.
constexpr bool kLeavesThread = sys::kWindows;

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

// What the thread that clears works with. It is the thread's as much as the folder's: where the thread is left to itself, the folder waits for the
// work alone, and not for ever, since Windows kills the threads of a process that ends without a word.
struct ScratchFolder::Clearing {
    stdfs::path parent;
    int number;                                 // of the program's own folder
    std::optional<file_lock::FileLock> lock;    // that folder's: held until both are through
    std::atomic<bool> stopped = false, is_done = false;

    Clearing(stdfs::path p, int n, file_lock::FileLock l) : parent(std::move(p)), number(n), lock(std::move(l)) {}

    void run() const;
    void wait(std::chrono::steady_clock::duration at_most) const {
        const auto start = std::chrono::steady_clock::now();
        while (!is_done && std::chrono::steady_clock::now() - start < at_most) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
};

ScratchFolder::ScratchFolder(stdfs::path parent, bool keeps) : parent_(std::move(parent)), keeps_(keeps) {
    for (int n = 1; n <= kMost && !clearing_; ++n) {
        const stdfs::path folder = numbered(parent_, n);
        if (!keeps_ && is_there(mark_of(folder))) continue;
        std::optional<file_lock::FileLock> lock = file_lock::try_acquire(lock_of(folder));
        if (!lock || (!keeps_ && is_there(mark_of(folder)))) continue;      // (marked by the one that held it until now)
        clearing_ = std::make_shared<Clearing>(parent_, n, std::move(*lock));
        folder_ = folder;
    }
    if (!clearing_) {
        folder_ = parent_ / "bodyverify-shared";        // (none of the numbered ones: their holders delete those when they end)
        return;
    }
    if (fs::is_link(parent_)) {
        clearing_->is_done = true;
        return;
    }
    if (!is_there(mark_of(folder_))) put_aside();
    if (keeps_) fs::write_text(mark_of(folder_), "CB_BUILD_FILES kept these files. No program uses or empties this folder until it is deleted.\n");
    thread_ = std::thread([work = clearing_] {
        try {
            work->run();
        } catch (const std::exception&) {   // (what is left there waits for the next program)
        }
        work->is_done = true;
    });
}

ScratchFolder::~ScratchFolder() {
    if (!clearing_) return;
    clearing_->stopped = true;
    if (thread_.joinable()) {               // (it stops after the file it is at)
        if (kLeavesThread) {
            clearing_->wait(std::chrono::seconds(1));
            thread_.detach();
        } else {
            thread_.join();
        }
    }
    if (!keeps_ && !fs::is_link(parent_)) clear(folder_, [] { return true; });
    if (clearing_->is_done) clearing_->lock.reset();        // (else the thread lets go of it)
}

void ScratchFolder::finish_clearing() {
    if (clearing_) clearing_->wait(std::chrono::hours(24));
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

void ScratchFolder::Clearing::run() const {
    const auto goes_on = [this] { return !stopped; };
    clear(aside_of(numbered(parent, number)), goes_on);
    for (int n = 1; n <= kMost && goes_on(); ++n) {
        const stdfs::path folder = numbered(parent, n);
        if (n == number || (!is_there(folder) && !is_there(aside_of(folder)))) continue;
        try {
            const std::optional<file_lock::FileLock> theirs = file_lock::try_acquire(lock_of(folder));
            if (!theirs) continue;
            if (!is_there(mark_of(folder))) clear(folder, goes_on);
            clear(aside_of(folder), goes_on);
        } catch (const Error&) {   // (its lock file cannot be opened: not ours to clear)
        }
    }
}

}  // namespace cb::toolchain
