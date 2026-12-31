// build/x86link/x86link.hpp -- CodeBreaker's x86 linker (docs/design/compiler-tools.md, "x86link: the linker"): OpenWatcom's wlink, built from its own
// source into this program (build/x86link, cb_wlink) and run in-process, so a link no longer starts wlink.exe.
//
//     x86link::Run r = x86link::link({"system", "dos", "file", "hello.obj", "name", "hello.exe"}, folder);
//     if (r.exit_code != 0) cb::err("{}", r.err);
//
// It behaves as wlink.exe given the same arguments, in the same working folder, with the same environment: the same files
// written, the same messages (banner and notes on stdout, warnings and errors on stderr, as wlink.exe's driver splits them)
// and the same exit code (0, or 1). `environment` overrides variables for the run (WATCOM, LIB, ...); the rest are the
// process's. Any number of links may run at once, each on its own thread: a link's state
// is its thread's (link/run_state.hpp). wlink's file layer opens every relative
// name in `folder` (build/tool_folder.hpp) and the process's working folder is never moved.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "build/memory_files.hpp"
#include "build/tool_run.hpp"

namespace cb::build::x86link {

using Run = ToolOutcome;   // exit_code, out (wlink.exe's stdout) and err (its stderr)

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

}  // namespace cb::build::x86link
