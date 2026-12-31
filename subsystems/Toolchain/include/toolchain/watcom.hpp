// toolchain/watcom.hpp -- compiling and linking reconstructed C with OpenWatcom.
//
// The pieces a whole-module build needs: the names its tools are started by. (How a module's imports are linked: toolchain/imports.hpp.)
//
//     OpenWatcom ow = OpenWatcom::from_settings(settings_root);   // CB_OPENWATCOM overrides the setting
//     ProcessSpec spec{.argv = {ow.cc(Target::Win32).string(), ...}};
//
// "ne" modules (16-bit Windows) compile with wcc, "pe" modules (32-bit) with wcc386. Nothing here is global: an OpenWatcom is a root path.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace cb::toolchain::watcom {

// The kind of module a build targets.
enum class Target {
    Win16,   // NE: wcc
    Win32,   // PE: wcc386
};

// Where a rebuilt DLL is based. The linker's default (0x400000) is exactly where ordinary computed values fall --
// the sum of two of the oracle's scratch pointers, say -- and a value inside the rebuilt image is taken for "an
// address of this build's own data", which the original cannot have: a correct body was then reported as passing
// a different argument. Up here nothing collides.
inline constexpr std::uint32_t kImageBase = 0x6E000000;
inline constexpr std::string_view kBaseOption = "option offset=0x6E000000\n";

// Who compiles, assembles and links, as a result names it.
inline constexpr std::string_view kCompilerName = "WinCompiler";
// Whether `program` can be started: a file, or the bare name of one that this program does the work of: `wcc`, `wcc386`, `wlink` and `wasm`
// (process::run answers them by their file name).
bool can_start(const std::filesystem::path& program);

// The from-source OpenWatcom release tree.
class OpenWatcom {
public:
    explicit OpenWatcom(std::filesystem::path root) : root_(std::move(root)) {}
    // The environment variable CB_OPENWATCOM when it is set and not empty, else `settings_root` (settings.json's
    // "openwatcom").
    static OpenWatcom from_settings(std::string_view settings_root);

    const std::filesystem::path& root() const { return root_; }

    // A tool that this program does the work of ('wcc', 'wcc386', 'wlink', 'wasm'), as process::run knows it: its name with `.exe`, and nothing of the
    // folder is needed. Empty for any other.
    std::filesystem::path tool(std::string_view name) const;
    // The C compiler for a target.
    std::filesystem::path cc(Target target) const { return tool(target == Target::Win16 ? "wcc" : "wcc386"); }

private:
    std::filesystem::path root_;
};

}  // namespace cb::toolchain::watcom
