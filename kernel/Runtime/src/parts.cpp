// core/parts.cpp -- see parts.hpp.
#include "core/parts.hpp"

#include <algorithm>
#include <cstdint>
#include <system_error>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"

namespace cb::parts {

const std::vector<std::string>& names() {
    static const std::vector<std::string>& all = *new std::vector<std::string>([] {
        using GetPartName = const char* (*)(std::uint32_t index);
        std::vector<std::string> out;
        if (const auto name = reinterpret_cast<GetPartName>(sys::own_export("CbProgram_GetPartName")))
            for (std::uint32_t i = 0; const char* const part = name(i); ++i) out.emplace_back(part);
        return out;
    }());
    return all;
}

bool has(std::string_view file_name) {
    return std::ranges::any_of(names(), [&](const std::string& part) { return text::iequals(part, file_name); });
}

bool is_inside(const std::filesystem::path& file) {
    if (names().empty() || !has(fs::to_text(file.filename()))) return false;
    std::error_code ec;
    return std::filesystem::equivalent(file.parent_path(), fs::executable_path().parent_path(), ec);
}

bool is_there(const std::filesystem::path& file) {
    std::error_code ec;
    return std::filesystem::is_regular_file(file, ec) || is_inside(file);
}

namespace {

// The folder CodeBreaker 4.0 was in, when an update put the one program at the place of the old one (bin; win64 or win32 of a USB stick's folder):
// the list of a download's files is there. Its settings and keys are in it, and stay in use.
std::filesystem::path folder_of_an_older_one(const std::filesystem::path& beside) {
    const std::string name = text::lower(fs::to_text(beside.filename()));
    std::error_code ec;
    if ((name == "bin" || name == "win64" || name == "win32") && std::filesystem::is_regular_file(beside.parent_path() / "installed-files.txt", ec)) return beside.parent_path();
    return {};
}

}  // namespace

Home home_of(const std::filesystem::path& program) {
    std::error_code ec;
    const std::filesystem::path beside = program.parent_path(), own = beside / "CodeBreaker data";
    if (std::filesystem::is_regular_file(beside / "settings.json", ec)) return {beside, true};
    if (const std::filesystem::path older = folder_of_an_older_one(beside); !older.empty()) return {older, sys::is_removable(beside)};
    if (std::filesystem::is_directory(own, ec) || sys::is_removable(beside)) return {own, true};
    if (sys::kWindows) {
        // (Windows XP has no LOCALAPPDATA)
        for (const char* const variable : {"LOCALAPPDATA", "APPDATA"})
            if (const auto data = env::path(variable)) return {*data / "CodeBreaker", false};
        return {own, true};
    }
    if (const auto data = env::path("XDG_DATA_HOME")) return {*data / "codebreaker", false};
    if (const auto user = env::path("HOME")) return {*user / ".local" / "share" / "codebreaker", false};
    return {own, true};
}

const Home& home() {
    static const Home& found = *new Home(names().empty() ? Home() : home_of(fs::executable_path()));
    return found;
}

std::filesystem::path licenses() {
    std::vector<std::filesystem::path> folders;
    if (!home().folder.empty()) folders.push_back(home().folder);
    for (std::filesystem::path at = fs::executable_path().parent_path();; at = at.parent_path()) {
        folders.push_back(at);   // (the top of a drive too: a USB stick's)
        if (!at.has_relative_path()) break;
    }
    for (const char* const name : {"LICENSES.txt", "NOTICE"})
        for (const std::filesystem::path& folder : folders)
            if (fs::is_file(folder / name)) return folder / name;
    return {};
}

namespace {
std::string& part_run() {
    static std::string& name = *new std::string;
    return name;
}
}  // namespace

void run_as(std::string_view file_name) { part_run() = file_name; }

std::filesystem::path this_program() {
    const std::filesystem::path file = fs::executable_path();
    return part_run().empty() ? file : file.parent_path() / fs::from_text(part_run());
}

}  // namespace cb::parts
