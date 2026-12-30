// base/shipped.cpp -- see shipped.hpp.
#include "base/shipped.hpp"

#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/config.hpp"
#include "core/crypto.hpp"
#include "core/data_file.hpp"
#include "core/file_lock.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::shipped {

namespace stdfs = std::filesystem;

namespace {

// The folders that are unpacked together, as what is in one names the others: the parts of a name are separated by ';'.
constexpr std::string_view kShParts[] = {
    "config/java;config/translate",
    "config/xna",
    "config/port",
    "subsystems/Xbox360;thirdparty/Bundled;config/knowledge/xbox360",   // (the runtime's build reads the last)
};

bool sh_in(std::string_view name, std::string_view folder) {
    return text::istarts_with(name, folder) && (name.size() == folder.size() || name[folder.size()] == '/');
}

// The folders to unpack for `name`: its part's, else its own folder.
std::vector<std::string> sh_folders(const std::string& name) {
    for (const std::string_view part : kShParts) {
        std::vector<std::string> folders;
        for (const std::string_view folder : text::split(part, ';')) folders.emplace_back(folder);
        if (std::ranges::any_of(folders, [&](const std::string& f) { return sh_in(name, f); })) return folders;
    }
    return {name.substr(0, name.rfind('/'))};
}

// The folders of the data file (and what lies in them loose, which goes first) as `out` has them: written where they differ, and what is
// no longer among them removed. A file that is right keeps its time, so a build does not start over.
void sh_unpack(const data_file::Source& source, const std::vector<std::string>& folders, const stdfs::path& out) {
    std::string state = source.id;
    std::vector<std::pair<stdfs::path, std::string>> files;   // where it is read, its name
    for (const std::string& folder : folders)
        for (const stdfs::path& file : fs::files_in(source.root / fs::from_text(folder), true)) {
            files.emplace_back(file, fs::to_text(file.lexically_relative(source.root)));
            std::error_code ec;
            if (stdfs::exists(file, ec))
                state += "\n" + files.back().second + " " + std::to_string(fs::file_size(file)) + " " + std::to_string(fs::kept_time(fs::last_write_time(file, ec)));
        }
    const stdfs::path stamp = out / ".unpacked" / fs::from_text(text::replace_all(folders.front(), "/", ".") + ".txt");
    std::error_code ec;
    const std::string wanted = crypto::to_hex(crypto::sha256(as_bytes(state)));
    const auto done = [&] { return stdfs::is_regular_file(stamp, ec) && fs::read_text(stamp) == wanted; };
    if (done()) return;
    const auto lock = file_lock::acquire(out / ".unpacked" / "lock", {}, std::nullopt, std::chrono::milliseconds(50));
    if (done()) return;   // (another CodeBreaker did it while this one waited)
    std::set<std::string> names;
    for (const auto& [file, name] : files) {
        names.insert(text::lower(name));
        const stdfs::path to = out / fs::from_text(name);
        const Bytes data = fs::read_file(file);
        if (stdfs::is_regular_file(to, ec) && fs::read_file(to) == data) continue;
        fs::write_file_atomic(to, data);
    }
    for (const std::string& folder : folders)
        for (const stdfs::path& file : fs::files_in(out / fs::from_text(folder), true))
            if (!names.contains(text::lower(fs::to_text(file.lexically_relative(out))))) stdfs::remove(file, ec);
    fs::write_file_atomic(stamp, as_bytes(wanted));
}

}  // namespace

stdfs::path on_disk(const stdfs::path& path, const stdfs::path& state) {
    if (!data_file::find(path) && !data_file::has_folder(path)) return path;
    const data_file::Source source = *data_file::source_of(path);
    std::error_code ec;
    const std::string whole = fs::to_text(stdfs::absolute(path, ec).lexically_normal());
    std::string name = whole.substr(std::min(whole.size(), fs::to_text(source.root).size() + 1));
    while (!name.empty() && name.back() == '/') name.pop_back();
    const stdfs::path out = stdfs::absolute(state, ec) / "own-files";
    const std::vector<std::string> folders = sh_folders(name);

    static std::mutex lock;
    static std::set<std::string> made;   // by this process
    const std::lock_guard hold(lock);
    if (made.insert(source.id + "|" + fs::to_text(out) + "|" + folders.front()).second) {
        try {
            sh_unpack(source, folders, out);
        } catch (...) {
            made.clear();
            throw;
        }
    }
    return out / fs::from_text(name);
}

stdfs::path on_disk(const stdfs::path& path) {
    if (!data_file::find(path) && !data_file::has_folder(path)) return path;   // (a checkout: the settings are not asked)
    return on_disk(path, config::current().state());
}

stdfs::path xbox360_root(const stdfs::path& root, const stdfs::path& state) { return on_disk(root / "thirdparty" / "Bundled", state).parent_path().parent_path(); }

}  // namespace cb::shipped
