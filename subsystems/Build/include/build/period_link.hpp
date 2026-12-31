// build/period_link.hpp -- the linker of the programs of the period (docs/design/compiler-tools.md): CodeBreaker's own, in the kernel
// (kernel/Core.BuildTools/src/build/link), run in this process, so a link starts no program.
//
//     period_link::Run r = period_link::link({"system", "dos", "file", "hello.obj", "name", "hello.exe"}, folder);
//     if (r.exit_code != 0) cb::err("{}", r.err);
//
// It takes the directives of OpenWatcom's wlink and has its exit codes (0, or 1); notes are in `out`, warnings and errors in `err`.
// `environment` overrides variables for the run (WATCOM, LIB, ...); the rest are the process's. CB_WLINK=x86link, in either, links with
// OpenWatcom's linker instead. Any number of links may run at once, each on its own thread: relative names are found from `folder` on, and
// the process's working folder is never moved.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "build/memory_files.hpp"
#include "build/tool_run.hpp"

namespace cb::build::period_link {

using Run = ToolOutcome;   // exit_code, out (notes) and err (warnings and errors)

bool available();

// From now on process::run runs `wlink` / `wlink.exe` with this linker instead of starting it (every caller: the build
// driver, the lanes, the writers), unless CB_WLINK=exe. The program calls it at startup (app/program.cpp).
void install();

// Whether links are Open Watcom's here, x86link's or those of the real wlink.exe (CB_WLINK), and not those of CodeBreaker's own linker, which reads a
// .res file in Microsoft's layout alone.
bool is_chosen();

// One link: wlink's arguments (what follows `wlink` on its command line), run in `folder`. `files`: objects given in memory.
Run link(const std::vector<std::string>& args, const std::filesystem::path& folder,
         const std::map<std::string, std::string>& environment = {}, MemoryFiles* files = nullptr);

}  // namespace cb::build::period_link
