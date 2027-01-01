// toolchain/wincompiler.hpp -- the names of CodeBreaker's own compilers, assembler and linker, as a build starts them.
//
//     ProcessSpec spec{.argv = {wincompiler::linker().string(), "@m.lnk"}, ...};
//
// They are no files: process::run knows the assembler and the linker by these names (build/own_front.hpp, install_tools) and the builds the two
// compilers, and the kernel's tools do the work. (How a module's imports are linked: toolchain/imports.hpp.)
#pragma once

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace cb::toolchain::wincompiler {

// The kind of module a build targets.
enum class Target {
    Win16,   // NE
    Win32,   // PE
};

// Where a rebuilt DLL is based. The linker's default (0x400000) is exactly where ordinary computed values fall --
// the sum of two of the oracle's scratch pointers, say -- and a value inside the rebuilt image is taken for "an
// address of this build's own data", which the original cannot have: a correct body was then reported as passing
// a different argument. Up here nothing collides.
inline constexpr std::uint32_t kImageBase = 0x6E000000;
inline constexpr std::string_view kBaseOption = "option offset=0x6E000000\n";

// Who compiles, assembles and links, as a result names it.
inline constexpr std::string_view kName = "WinCompiler";

// Defined in every compile of a build: who compiles, for C that asks (`#pragma aux` is understood).
inline constexpr std::string_view kMacro = "__WINCOMPILER__";

// The tools by name, without `.exe`.
inline constexpr std::string_view kCompiler16 = "cb_cc16";
inline constexpr std::string_view kCompiler32 = "cb_cc32";
inline constexpr std::string_view kAssembler = "cb_asm";
inline constexpr std::string_view kLinker = "cb_link";

// The same as a program to start, with `.exe`.
std::filesystem::path compiler(Target target);
std::filesystem::path assembler();
std::filesystem::path linker();

// Whether `program` can be started: a file, or the bare name of one of ours.
bool can_start(const std::filesystem::path& program);

}  // namespace cb::toolchain::wincompiler
