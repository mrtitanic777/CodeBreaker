// build/own_front.hpp -- the module builds with WinCompiler's own compiler (Core.dll's CB_COMPILER_OWN_16 and _32) in the place of Open Watcom's
// wcc and wcc386: CB_OWN_FRONT=1. Without it nothing here is used.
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

#include "build/x86cc/x86cc.hpp"
#include "toolchain/watcom.hpp"

namespace cb::build::own_front {

// CB_OWN_FRONT, read once.
bool wanted();

// Whether it is wanted, and `compiler` is wcc or wcc386 (with or without .exe), which it stands in for.
bool takes(const std::filesystem::path& compiler);

// One of Open Watcom's programs, by its name (`wcc`, `wlink`, `wasm`), for a 16-bit build. When our own front end is wanted that is the name alone: this
// program does the work of them all itself, and nothing of Open Watcom's folder is needed. Else it is the installed one, empty when there is none.
std::filesystem::path tool(const toolchain::watcom::OpenWatcom& open_watcom, std::string_view name);

// From now on process::run runs `wasm` / `wasm.exe` inside this program (Core.dll's CB_ASSEMBLER_X86) where it is wanted, unless CB_WASM=exe.
// The program calls it at startup.
void install_assembler();

// What it is made of, for the keys of cached compiles.
std::string_view identity();

// wcc's (or wcc386's) switches as cl's; a source file stays as it is. Throws Error at one that it does not know: it may change the code.
std::vector<std::string> switches(x86cc::Target target, std::span<const std::string> wcc);

// One compile of the files in `folder`; its messages are in `out`.
x86cc::Run compile(const std::filesystem::path& compiler, std::span<const std::string> wcc, const std::filesystem::path& folder,
                   const std::map<std::string, std::string>& environment);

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
