// build/own_tools.hpp -- WinCompiler's own compiler, linker, librarians and resource compiler (Core.dll's), called as makefiles call Microsoft's cl,
// LINK, LIB, IMPLIB, ML and RC.
//
//     own_tools::run(own_tools::Tool::Compiler, Processor::i386, {"/c", "/O2", "a.c"}, folder, own_tools::variables());
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "build/tool_run.hpp"

namespace cb::build::own_tools {

enum class Tool : std::uint8_t { Compiler, Linker, Librarian, ImportLibrarian, Assembler, ResourceCompiler };       // (ImportLibrarian: 16 bits, whatever the target; Assembler: as the source says)

// Whether there is a kernel (Core.dll) beside this program with them in it.
bool available();

// The variables those tools look at, CL, LINK, ML, INCLUDE and LIB, as this process has them.
std::map<std::string, std::string> variables();

// One run in `folder`: the same files, messages (in `out`) and exit code as Microsoft's. Throws Error when it could not run at all.
ToolOutcome run(Tool tool, Processor target, const std::vector<std::string>& arguments, const std::filesystem::path& folder,
               const std::map<std::string, std::string>& environment);

// What is to be done with the arguments of `codebreaker cl`, `link`, `lib` and `rc`: `--target i86|i386` may stand first.
struct Call {
    Processor target = Processor::i386;
    bool has_target = false;
    std::vector<std::string> arguments;
};
// Throws UsageError at a target that there is not.
Call call_of(std::span<const std::string> arguments);

// Whether these are the words of Open Watcom's linker (`system dos file a.obj`) and not Microsoft's LINK's: `codebreaker link` takes both. A file
// of directives (`@NAME`) is looked into, in `folder`.
bool are_directives(std::span<const std::string> arguments, const std::filesystem::path& folder);

// One link with such words by our own linker. The C library that the objects ask for and the import libraries of Windows are ours where no folder of
// `libpath` or LIB has one by that name.
ToolOutcome link_directives(const std::vector<std::string>& arguments, const std::filesystem::path& folder, const std::map<std::string, std::string>& environment);

}  // namespace cb::build::own_tools
