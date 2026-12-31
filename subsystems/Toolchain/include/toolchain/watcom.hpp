// toolchain/watcom.hpp -- compiling and linking reconstructed C with OpenWatcom.
//
// The pieces a whole-module build needs: where the tools are and the environment they run in, the flags a
// reconstruction is compiled with. (How a module's imports are linked: toolchain/imports.hpp.)
//
//     OpenWatcom ow = OpenWatcom::from_settings(settings_root);   // CB_OPENWATCOM overrides the setting
//     ProcessSpec spec{.argv = {ow.cc(Target::Win32).string(), ...}, .env = ow.environment(Target::Win32)};
//
// "ne" modules (16-bit Windows) compile with wcc and link against lib286/win; "pe" modules (32-bit) with
// wcc386 against lib386/nt. Nothing here is global: an OpenWatcom is a root path.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace cb::toolchain::watcom {

// The kind of module a build targets.
enum class Target {
    Win16,   // NE: wcc, headers h/win, libraries lib286/win
    Win32,   // PE: wcc386, headers h/nt, libraries lib386/nt
};

// The compiler emits calls to its own runtime helpers for some constructs: __TryInit/__TryUnwind/__Except for
// __try/__except, and 64-bit arithmetic and floating-point helpers. They live in the C runtime library; without
// it every body using such a construct failed to link. Local stubs for a body's callees are defined in the
// object and still take precedence.
inline constexpr std::string_view kRuntimeLibrary = "library clib3r.lib\n";

// Where a rebuilt DLL is based. The linker's default (0x400000) is exactly where ordinary computed values fall --
// the sum of two of the oracle's scratch pointers, say -- and a value inside the rebuilt image is taken for "an
// address of this build's own data", which the original cannot have: a correct body was then reported as passing
// a different argument. Up here nothing collides.
inline constexpr std::uint32_t kImageBase = 0x6E000000;
inline constexpr std::string_view kBaseOption = "option offset=0x6E000000\n";

// Unless CB_OWN_FRONT=0, read once: this program does the work of `wcc`, `wcc386`, `wlink` and `wasm` itself (process::run answers them by their file name).
bool is_replaced();
// Who compiles, assembles and links, as a result names it: "WinCompiler" where this program does it itself, else "OpenWatcom".
std::string_view compiler_name();
// Whether `program` can be started: a file, or the bare name of one that this program does the work of.
bool can_start(const std::filesystem::path& program);

// The from-source OpenWatcom release tree.
class OpenWatcom {
public:
    explicit OpenWatcom(std::filesystem::path root) : root_(std::move(root)) {}
    // The environment variable CB_OPENWATCOM when it is set and not empty, else `settings_root` (settings.json's
    // "openwatcom").
    static OpenWatcom from_settings(std::string_view settings_root);

    const std::filesystem::path& root() const { return root_; }

    // The folder of its programs: binnt64, or binnt where Windows is 32-bit or the 64-bit ones are not installed.
    // On Linux binl64 or binl, where an OpenWatcom for Linux is what is installed.
    std::filesystem::path bin_dir() const;

    // The absolute path of a tool ('wcc', 'wcc386', 'wlink', 'wasm', 'wrc'; `.exe` is added; on Linux
    // its Linux program first), or empty when
    // OpenWatcom is not built. Absolute because Windows CreateProcess searches the CALLER's PATH, not the
    // environment passed in. Where this program does its work (is_replaced) it is the name alone, and
    // nothing of the folder is needed.
    std::filesystem::path tool(std::string_view name) const;
    // The C compiler for a target.
    std::filesystem::path cc(Target target) const { return tool(target == Target::Win16 ? "wcc" : "wcc386"); }
    // Header search directories: Win16 uses h/win, Win32 uses h/nt.
    std::vector<std::filesystem::path> include_dirs(Target target) const;
    // The runtime library directory (the Win16 one holds libentry.obj + clib*.lib).
    std::filesystem::path lib_dir(Target target) const;
    // The linker's lines for the folders of its libraries: that one, and the one above it with the libraries of floating point.
    // (`system nt_dll` and the like name them only where Open Watcom's own linker reads its wlink.lnk.) None where this program's own linker does the work.
    std::vector<std::string> library_folder_lines(Target target) const;
    // What to set in the environment of OpenWatcom's tools, over the inherited one: WATCOM, INCLUDE,
    // WLINK_LNK, a PATH that begins with the tools' folder, and the switch that lets them run from the current
    // directory. Nothing where this program's own tools do the work: they read nothing of the folder.
    std::map<std::string, std::string> environment(Target target) const;

private:
    std::filesystem::path root_;
};

}  // namespace cb::toolchain::watcom
