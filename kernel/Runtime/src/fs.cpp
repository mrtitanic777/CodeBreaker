// core/fs.cpp -- the parts of core/fs.hpp that are the same on every platform, built on the platform's primitives
// (fs_win.cpp, fs_posix.cpp).
#include "core/fs.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <utility>
#include <vector>

#include "core/data_file.hpp"
#include "core/error.hpp"

namespace cb::fs {

std::string unique_suffix() {
    static std::atomic<std::uint32_t> counter{0};
    return std::format("{:x}-{:x}-{:x}", process_id(), monotonic_ticks() & 0xFFFFFFFFu, counter.fetch_add(1));
}

bool is_plain_name(std::string_view name) {
    if (name.empty() || name == "." || name == "..") return false;
    return name.find_first_of(std::string_view("/\\:\0", 4)) == std::string_view::npos;
}

std::optional<stdfs::path> safe_join(const stdfs::path& root, std::string_view relative) {
    if (relative.find('\0') != std::string_view::npos) return std::nullopt;
    if (!relative.empty() && (relative.front() == '/' || relative.front() == '\\')) return std::nullopt;   // rooted
    stdfs::path out = root;
    bool any = false;
    std::size_t start = 0;
    while (start <= relative.size()) {
        std::size_t end = relative.find_first_of("/\\", start);
        if (end == std::string_view::npos) end = relative.size();
        const std::string_view part = relative.substr(start, end - start);
        start = end + 1;
        if (part.empty() || part == ".") continue;
        if (part == ".." || part.find(':') != std::string_view::npos) return std::nullopt;
        out /= from_text(part);
        any = true;
    }
    if (!any) return std::nullopt;
    return out;
}

bool is_file(const stdfs::path& p) {
    std::error_code ec;
    return stdfs::is_regular_file(p, ec) || (!stdfs::exists(p, ec) && data_file::find(p));
}

bool is_folder(const stdfs::path& p) {
    std::error_code ec;
    return stdfs::is_directory(p, ec) || (!stdfs::exists(p, ec) && data_file::has_folder(p));
}

bool is_there(const stdfs::path& p) {
    std::error_code ec;
    return stdfs::exists(p, ec) || data_file::find(p) || data_file::has_folder(p);
}

namespace {

// Both lists, sorted; a path that is in both once (on the disk or in the data file, it is the same name to a reader).
std::vector<stdfs::path> merged(std::vector<stdfs::path> found, std::vector<stdfs::path> packed) {
    found.insert(found.end(), std::make_move_iterator(packed.begin()), std::make_move_iterator(packed.end()));
    std::sort(found.begin(), found.end());
    found.erase(std::unique(found.begin(), found.end()), found.end());
    return found;
}

}  // namespace

void keep_packed(const stdfs::path& p) {
    std::error_code ec;
    if (stdfs::exists(p, ec)) return;
    if (const std::optional<std::string_view> packed = data_file::find(p)) write_file(p, as_bytes(*packed));
}

std::vector<stdfs::path> files_in(const stdfs::path& folder, bool deep) {
    std::vector<stdfs::path> found;
    std::error_code ec, one;
    if (deep) {
        for (stdfs::recursive_directory_iterator it(folder, stdfs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(one)) found.push_back(it->path());
    } else {
        for (stdfs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(one)) found.push_back(it->path());
    }
    return merged(std::move(found), data_file::files(folder, deep));
}

std::vector<stdfs::path> folders_in(const stdfs::path& folder) {
    std::vector<stdfs::path> found;
    std::error_code ec, one;
    for (stdfs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory(one)) found.push_back(it->path());
    return merged(std::move(found), data_file::folders(folder));
}

std::string read_text(const stdfs::path& p) {
    Bytes b = read_file(p);
    return std::string(as_text(b));
}

void write_text(const stdfs::path& p, std::string_view text) { write_file(p, as_bytes(text)); }

// ---- ScopedTempDir ------------------------------------------------------------------------------------

ScopedTempDir::ScopedTempDir(std::string_view prefix, const std::optional<stdfs::path>& base) {
    const stdfs::path root = full_names(base ? *base : stdfs::temp_directory_path());
    make_dirs(root);
    path_ = root / from_text(std::string(prefix) + "-" + unique_suffix());
    make_dirs(path_);
}

ScopedTempDir::ScopedTempDir(ScopedTempDir&& other) noexcept : path_(std::move(other.path_)) { other.path_.clear(); }

ScopedTempDir& ScopedTempDir::operator=(ScopedTempDir&& other) noexcept {
    if (this != &other) {
        this->~ScopedTempDir();
        path_ = std::move(other.path_);
        other.path_.clear();
    }
    return *this;
}

ScopedTempDir::~ScopedTempDir() {
    if (path_.empty()) return;
    try {
        remove_tree(path_);
    } catch (...) {
        // Destructors must not throw; a folder that cannot be removed is left for the next sweep.
    }
}

stdfs::path ScopedTempDir::release() {
    stdfs::path out = std::move(path_);
    path_.clear();
    return out;
}


ScopedEnv::ScopedEnv(std::string_view name, std::optional<std::string_view> value)
    : name_(name), previous_(get_env(name)) {
    set_env(name_, value);
}

ScopedEnv::~ScopedEnv() {
    set_env(name_, previous_ ? std::optional<std::string_view>(*previous_) : std::nullopt);
}

std::optional<stdfs::path> which(std::string_view name) {
    const std::optional<std::string> path = get_env("PATH");
    if (!path) return std::nullopt;
#ifdef _WIN32
    constexpr char separator = ';';
    std::vector<std::string> extensions = {""};
    const std::string pathext = get_env("PATHEXT").value_or(".COM;.EXE;.BAT;.CMD");
    for (std::size_t at = 0; at <= pathext.size();) {
        const std::size_t end = std::min(pathext.find(';', at), pathext.size());
        if (end > at) extensions.push_back(pathext.substr(at, end - at));
        at = end + 1;
    }
#else
    constexpr char separator = ':';
    const std::vector<std::string> extensions = {""};
#endif
    for (std::size_t at = 0; at <= path->size();) {
        const std::size_t end = std::min(path->find(separator, at), path->size());
        if (end > at) {
            const stdfs::path dir = from_text(std::string_view(*path).substr(at, end - at));
            for (const std::string& extension : extensions) {
                const stdfs::path candidate = dir / (std::string(name) + extension);
                std::error_code ec;
                if (stdfs::is_regular_file(candidate, ec)) return candidate;
            }
        }
        at = end + 1;
    }
    return std::nullopt;
}

std::int64_t kept_time(stdfs::file_time_type when) {
    if (when == stdfs::file_time_type::min()) return 0;
    using Ticks = std::chrono::duration<std::int64_t, std::ratio<1, 10'000'000>>;
    return std::chrono::floor<Ticks>(std::chrono::clock_cast<std::chrono::system_clock>(when).time_since_epoch()).count();
}

}  // namespace cb::fs
