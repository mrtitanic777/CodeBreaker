#include "core/testing_work.hpp"

#include <chrono>
#include <mutex>
#include <optional>

#include "core/fs.hpp"
#include "core/testing.hpp"

namespace cb::testing {

namespace {

std::mutex g_lock;
std::optional<std::filesystem::path> g_folder;

void clear_old(const std::filesystem::path& runs) {
    std::error_code ec;
    const auto now = std::filesystem::file_time_type::clock::now();
    for (std::filesystem::directory_iterator it(runs, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code age;
        const auto written = fs::last_write_time(it->path(), age);
        if (!age && now - written > std::chrono::hours(24)) std::filesystem::remove_all(it->path(), age);
    }
}

}  // namespace

std::filesystem::path work_path(std::string_view relative) {
    std::lock_guard hold(g_lock);
    if (!g_folder) {
        const std::filesystem::path runs = data_path("../work/test-runs");
        clear_old(runs);
        const std::filesystem::path folder = runs / fs::from_text(fs::unique_suffix());
        fs::make_dirs(folder);
        g_folder = folder;
    }
    return *g_folder / fs::from_text(relative);
}

void finish_work(bool keep) {
    std::lock_guard hold(g_lock);
    if (!g_folder || keep) return;
    std::error_code ec;
    std::filesystem::remove_all(*g_folder, ec);
    g_folder.reset();
}

}  // namespace cb::testing
