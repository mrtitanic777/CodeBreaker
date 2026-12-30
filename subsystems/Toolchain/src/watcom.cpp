#include "toolchain/watcom.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <mutex>
#include <optional>

#include "core/env.hpp"
#include "core/file_lock.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"
#include "core/ascii.hpp"

namespace cb::toolchain::watcom {

namespace stdfs = std::filesystem;

namespace {

using cb::text::is_word;

constexpr std::array<std::string_view, 4> kReplaced = {"wcc", "wcc386", "wlink", "wasm"};

bool is_of_ours(std::string_view name) { return std::ranges::find(kReplaced, name) != kReplaced.end(); }

// `identifier@digits`, the decoration of a __stdcall name.
bool is_stdcall_name(std::string_view s) {
    const std::size_t at = s.find('@');
    if (at == std::string_view::npos || !text::is_identifier(s.substr(0, at))) return false;
    const std::string_view digits = s.substr(at + 1);
    return !digits.empty() && std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// `?` followed by word characters, `@`, `$` and `?`: a C++ mangled name.
bool is_cxx_name(std::string_view s) {
    if (s.size() < 2 || s[0] != '?') return false;
    return std::all_of(s.begin() + 1, s.end(), [](char c) { return is_word(c) || c == '@' || c == '$' || c == '?'; });
}

// The file name without its last extension, upper-cased: the DLL as the original names it.
std::string module_of(std::string_view dll) {
    const std::size_t dot = dll.rfind('.');
    return text::upper(dot == std::string_view::npos || dot == 0 ? dll : dll.substr(0, dot));
}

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

bool is_replaced() {
    static const bool is = env::flag("CB_OWN_FRONT", true);
    return is;
}

bool can_start(const stdfs::path& program) {
    std::error_code ec;
    return stdfs::is_regular_file(program, ec) || (is_replaced() && !program.has_parent_path() && is_of_ours(fs::to_text(program.stem())));
}

OpenWatcom OpenWatcom::from_settings(std::string_view settings_root) {
    const std::optional<std::string> env = env::get("CB_OPENWATCOM");
    return OpenWatcom(fs::from_text(env && !env->empty() ? std::string_view(*env) : settings_root));
}

stdfs::path OpenWatcom::bin_dir() const {
    // (a 32-bit program on 64-bit Windows is told the computer's own processor there)
    static const bool runs_64_bit = sizeof(void*) == 8 || env::get("PROCESSOR_ARCHITEW6432").has_value();
    std::error_code ec;
    if (!sys::kWindows)   // (an OpenWatcom installed for Linux; a Windows one serves too, for its headers, libraries and wlink.lnk)
        for (const char* name : {"binl64", "binl"})
            if (stdfs::exists(root_ / name / "wcc", ec) && stdfs::exists(root_ / name / "wlink.lnk", ec)) return root_ / name;
    if (!runs_64_bit || !stdfs::is_directory(root_ / "binnt64", ec)) {
        if (stdfs::is_directory(root_ / "binnt", ec)) return root_ / "binnt";
    }
    return root_ / "binnt64";
}

stdfs::path OpenWatcom::tool(std::string_view name) const {
    const std::string stem(text::iends_with(name, ".exe") ? name.substr(0, name.size() - 4) : name);
    if (is_replaced() && is_of_ours(stem)) return stem + ".exe";
    if (root_.empty()) return {};
    const stdfs::path bin = bin_dir();
    std::error_code ec;
    if (!sys::kWindows && stdfs::is_regular_file(bin / stem, ec)) return bin / stem;
    const stdfs::path p = bin / (stem + ".exe");
    return stdfs::exists(p, ec) ? p : stdfs::path();
}

std::vector<stdfs::path> OpenWatcom::include_dirs(Target target) const {
    const stdfs::path h = root_ / "h";
    return {h, h / (target == Target::Win16 ? "win" : "nt")};
}

stdfs::path OpenWatcom::lib_dir(Target target) const {
    return target == Target::Win16 ? root_ / "lib286" / "win" : root_ / "lib386" / "nt";
}

std::map<std::string, std::string> OpenWatcom::environment(Target target) const {
    std::string include;
    for (const stdfs::path& dir : include_dirs(target)) {
        if (!include.empty()) include += ';';
        include += fs::to_text(dir);
    }
    const std::string bin = fs::to_text(bin_dir());
    std::map<std::string, std::string> env;
    env["NoDefaultCurrentDirectoryInExePath"] = "";   // OpenWatcom runs its own tools from the current directory
    env["WATCOM"] = fs::to_text(root_);
    env["INCLUDE"] = include;
    env["WLINK_LNK"] = fs::to_text(bin_dir() / "wlink.lnk");
    env["PATH"] = bin + (sys::kWindows ? ";" : ":") + env::get("PATH").value_or("");
    return env;
}

std::shared_ptr<const ImportMap> ImportMaps::of(const stdfs::path& module) {
    std::lock_guard<std::mutex> hold(lock_);
    if (const auto it = maps_.find(module); it != maps_.end()) return it->second;
    auto map = std::make_shared<ImportMap>();
    std::vector<ImportedName> imported;
    try {
        imported = reader_(module);
    } catch (const std::exception& e) {
        // Not a readable PE: no imports. This is an isolation boundary: a module that cannot be read must not stop
        // the build of the others; the empty map is the answer, and callers see no import for any name.
        log::debug("imports of " + fs::to_text(module) + ": " + e.what());
    }
    for (const ImportedName& i : imported) {
        std::string c;
        if (text::is_identifier(i.name)) {
            c = i.name;
        } else if (is_stdcall_name(i.name) || is_cxx_name(i.name)) {
            c = text::sanitize_identifier(i.name);
        } else {
            continue;   // an import by ordinal ("#12") or a name no C identifier can stand for
        }
        map->try_emplace(c, module_of(i.dll));   // the first DLL wins
        if (c != i.name) export_names_[c] = i.name;
    }
    maps_.emplace(module, map);
    return map;
}

std::string ImportMaps::export_name(const std::string& c_name) const {
    std::lock_guard<std::mutex> hold(lock_);
    const auto it = export_names_.find(c_name);
    return it == export_names_.end() ? c_name : it->second;
}

std::string import_lines(std::span<const std::string> externs, std::span<const std::string> wanted, const ImportMap& imports,
                         const ImportMaps& names, const std::unordered_map<std::string, NumberedImport>* numbered) {
    std::vector<std::string_view> sorted(wanted.begin(), wanted.end());
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
    std::string out;
    for (const std::string_view n : sorted) {
        for (const std::string& sym : externs) {
            // the decoration adds ONE underscore: `__lread@12` is `_lread`, not `lread`
            std::string_view bare = sym;
            if (bare.starts_with('_')) bare.remove_prefix(1);
            bare = bare.substr(0, bare.find('@'));
            if (bare != n) continue;
            const std::string key(n);
            if (numbered != nullptr) {
                if (const auto num = numbered->find(key); num != numbered->end()) {
                    out += "import '" + sym + "' '" + num->second.dll + "'." + std::to_string(num->second.number) + "\n";
                    break;
                }
            }
            if (const auto dll = imports.find(key); dll != imports.end()) {
                out += "import '" + sym + "' '" + dll->second + "'.'" + names.export_name(key) + "'\n";
            }
            break;
        }
    }
    return out;
}

}  // namespace cb::toolchain::watcom
