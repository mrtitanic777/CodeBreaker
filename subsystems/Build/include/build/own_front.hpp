// build/own_front.hpp -- the module builds with WinCompiler's own compiler (Core.dll's CB_COMPILER_OWN_16 and _32) in the place of Open Watcom's
// wcc and wcc386. With CB_OWN_FRONT=0 nothing here is used.
//
//     if (own_front::takes(cc.exe)) run = own_front::compile(cc.exe, {"-mm", "-w0", "f0001.c"}, folder, cc.env);
//
// It is given wcc's switches, as the builds write them, and says what cl says.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "build/tool_run.hpp"
#include "toolchain/watcom.hpp"

namespace cb::build::own_front {

// CB_OWN_FRONT (toolchain::watcom::is_replaced).
bool wanted();

// Whether it is wanted, and `compiler` is wcc or wcc386 (with or without .exe), which it stands in for.
bool takes(const std::filesystem::path& compiler);

// From now on process::run runs `wasm` (Core.dll's CB_ASSEMBLER_X86) and `wlink` (period_link.hpp) inside this program where it is wanted, unless CB_WASM=exe or
// CB_WLINK=exe. Every program that makes builds needs it: engine::install_lane_makers calls it. A second call does nothing.
void install_tools();

// wcc's (or wcc386's) switches as cl's; a source file stays as it is. Throws Error at one that it does not know: it may change the code.
std::vector<std::string> switches(Processor target, std::span<const std::string> wcc);

// The folders of its headers for a compile in this environment: INCLUDE, or else those of our own C library.
std::string include_folders(const std::map<std::string, std::string>& environment);

// One compile of the files in `folder`; its messages are in `out`.
ToolOutcome compile(const std::filesystem::path& compiler, std::span<const std::string> wcc, const std::filesystem::path& folder,
                   const std::map<std::string, std::string>& environment);

// The same for a program by itself (`codebreaker compile`): also where the module builds use another compiler, and with the headers that CodeBreaker
// brings, its C library's and those of Windows, where `folder` and the folders of INCLUDE have not the one asked for.
ToolOutcome compile_alone(Processor target, std::span<const std::string> wcc, const std::filesystem::path& folder);

// One compile with cl's own switches, as they are: also where the module builds use another compiler.
ToolOutcome compile_as_cl(Processor target, const std::vector<std::string>& arguments, const std::filesystem::path& folder,
                         const std::map<std::string, std::string>& environment = {});

// The local variables of the C file `source` in `folder` that are read and that nothing gives a value, sorted and each once: what wcc's warning W200
// names. None when the file does not compile.
std::vector<std::string> never_set(const std::filesystem::path& compiler, std::span<const std::string> wcc, const std::string& source,
                                   const std::filesystem::path& folder, const std::map<std::string, std::string>& environment);

// The first error among its messages: the line of the source file `source`, 0 when it is about another file or none, and its text (`C2065: 'x' : ...`).
struct Complaint {
    std::size_t line = 0;
    std::string text;
};
std::optional<Complaint> first_error(std::string_view messages, std::string_view source);

}  // namespace cb::build::own_front
