#include "toolchain/watcom.hpp"

#include <algorithm>
#include <array>
#include <optional>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::toolchain::watcom {

namespace stdfs = std::filesystem;

namespace {

constexpr std::array<std::string_view, 4> kReplaced = {"wcc", "wcc386", "wlink", "wasm"};

bool is_of_ours(std::string_view name) { return std::ranges::find(kReplaced, name) != kReplaced.end(); }

}  // namespace

bool can_start(const stdfs::path& program) {
    std::error_code ec;
    return stdfs::is_regular_file(program, ec) || (!program.has_parent_path() && is_of_ours(fs::to_text(program.stem())));
}

OpenWatcom OpenWatcom::from_settings(std::string_view settings_root) {
    const std::optional<std::string> env = env::get("CB_OPENWATCOM");
    return OpenWatcom(fs::from_text(env && !env->empty() ? std::string_view(*env) : settings_root));
}

stdfs::path OpenWatcom::tool(std::string_view name) const {
    const std::string stem(text::iends_with(name, ".exe") ? name.substr(0, name.size() - 4) : name);
    return is_of_ours(stem) ? stdfs::path(stem + ".exe") : stdfs::path();
}

}  // namespace cb::toolchain::watcom
