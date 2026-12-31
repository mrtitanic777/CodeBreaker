#include "toolchain/watcom.hpp"

#include <algorithm>
#include <array>
#include <optional>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"

namespace cb::toolchain::watcom {

namespace stdfs = std::filesystem;

namespace {

constexpr std::array<std::string_view, 4> kReplaced = {"wcc", "wcc386", "wlink", "wasm"};

bool is_of_ours(std::string_view name) { return std::ranges::find(kReplaced, name) != kReplaced.end(); }

// Whether links are Open Watcom's: those of its linker in this program, or of the program wlink.exe.
bool links_with_wlink() {
    const std::string choice = env::get("CB_WLINK").value_or("");
    return !is_replaced() || choice == "x86link" || choice == "exe";
}

}  // namespace

bool is_replaced() {
    static const bool is = env::flag("CB_OWN_FRONT", true);
    return is;
}

std::string_view compiler_name() { return is_replaced() ? "WinCompiler" : "OpenWatcom"; }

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

std::vector<std::string> OpenWatcom::library_folder_lines(Target target) const {
    if (!links_with_wlink()) return {};
    const stdfs::path folder = lib_dir(target);
    return {"libpath " + fs::to_text(folder), "libpath " + fs::to_text(folder.parent_path())};
}

std::map<std::string, std::string> OpenWatcom::environment(Target target) const {
    if (!links_with_wlink() && env::get("CB_WASM").value_or("") != "exe") return {};
    const std::string bin = fs::to_text(bin_dir());
    std::map<std::string, std::string> env;
    env["NoDefaultCurrentDirectoryInExePath"] = "";   // OpenWatcom runs its own tools from the current directory
    env["WATCOM"] = fs::to_text(root_);
    if (!is_replaced()) {   // (our own compiler has headers of its own)
        std::string include;
        for (const stdfs::path& dir : include_dirs(target)) include += (include.empty() ? "" : ";") + fs::to_text(dir);
        env["INCLUDE"] = include;
    }
    env["WLINK_LNK"] = fs::to_text(bin_dir() / "wlink.lnk");
    env["PATH"] = bin + (sys::kWindows ? ";" : ":") + env::get("PATH").value_or("");
    return env;
}

}  // namespace cb::toolchain::watcom
