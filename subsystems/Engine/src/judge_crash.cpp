// engine/judge_crash.cpp -- see judge_crash.hpp.
#include "engine/judge_crash.hpp"

#include <algorithm>
#include <exception>
#include <format>
#include <system_error>
#include <vector>

#include "core/fs.hpp"

namespace cb::engine {

namespace stdfs = std::filesystem;

namespace {

bool is_crash_file(const stdfs::path& file) {
    const std::string name = fs::to_text(file.filename()), kind = fs::to_text(file.extension());
    return name.starts_with("crash-") && (kind == ".txt" || kind == ".dmp");
}

std::vector<stdfs::path> crash_files(const stdfs::path& folder) {
    std::vector<stdfs::path> out;
    std::error_code ec;
    for (stdfs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        if (is_crash_file(it->path())) out.push_back(it->path());
    return out;
}

// All but the newest `kept` crashes removed, each with both of its files.
void remove_old(const stdfs::path& folder, std::size_t kept) {
    struct Crash {
        stdfs::file_time_type when;
        std::string stem;
    };
    std::vector<Crash> crashes;
    std::error_code ec;
    for (const stdfs::path& file : crash_files(folder)) {
        const std::string stem = fs::to_text(file.stem());
        const stdfs::file_time_type when = stdfs::last_write_time(file, ec);
        const auto known = std::ranges::find(crashes, stem, &Crash::stem);
        if (known == crashes.end()) crashes.push_back({when, stem});
        else known->when = std::max(known->when, when);
    }
    std::ranges::sort(crashes, std::ranges::greater{}, &Crash::when);
    for (std::size_t i = kept; i < crashes.size(); ++i)
        for (const char* kind : {".txt", ".dmp"}) stdfs::remove(folder / (crashes[i].stem + kind), ec);
}

}  // namespace

std::string keep_crashes(const stdfs::path& folder, const stdfs::path& state) {
    try {
        const std::vector<stdfs::path> left = crash_files(folder);
        if (left.empty()) return {};
        const stdfs::path place = state / "judge_crashes";
        std::error_code ec;
        stdfs::create_directories(place, ec);
        std::string named;
        for (const stdfs::path& file : left) {
            const stdfs::path kept = place / file.filename();
            stdfs::rename(file, kept, ec);
            if (ec) {   // (another drive)
                stdfs::copy_file(file, kept, stdfs::copy_options::overwrite_existing, ec);
                if (ec) continue;
            }
            // (the text is the one to read first)
            if (named.empty() || kept.extension() == ".txt") named = fs::to_text(kept);
        }
        remove_old(place, kCrashesKept);
        return named;
    } catch (const std::exception&) {
        return {};
    }
}

}  // namespace cb::engine
