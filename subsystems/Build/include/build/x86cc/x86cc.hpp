// build/x86cc/x86cc.hpp -- CodeBreaker's x86 C compilers: OpenWatcom's wcc (16-bit code) and wcc386 (32-bit), built from
// their own source into this program (build/x86cc: cb_wcc_i86, cb_wcc_386) and run in-process, so a compile no longer
// starts wcc.exe or wcc386.exe.
//
//     x86cc::Run r = x86cc::compile(x86cc::Target::i386, {"-bt=nt", "-fo=hello.obj", "hello.c"}, folder);
//     if (r.exit_code != 0) cb::err("{}", r.err);
//
// It behaves as the program given the same arguments, in the same working folder, with the same environment: the same
// object and error file, the same messages (banner and notes on stdout, warnings and errors on stderr, as the drivers split
// them: watcom/c/idedrv.c) and the same exit code (0, or 1). `environment` overrides variables for the run (INCLUDE,
// WATCOM, WCC386, ...); the rest are the process's. The compiler's file layer opens every relative name in `folder`
// (build/tool_folder.hpp): the process's working folder is never moved. Any number of compiles may run at once, each on its own thread: each has
// a state of its own (run/cbrun.hpp), new at its start and gone at its end, so it gets what a process of its own would.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "build/memory_files.hpp"
#include "build/owide/run.hpp"
#include "build/x86cc/l2body.hpp"

namespace cb::build::x86cc {

enum class Target { i86, i386 };

using Run = owide::Run;   // exit_code, out (the program's stdout) and err (its stderr)

bool available();
// What the compilers built into this program are made of (a hash of build/x86cc: identity.cmake): part of a cached compile's key, in place of
// the bytes of a wcc.exe the compile never runs. "" where they are not built in.
std::string_view identity();

// From now on process::run runs `wcc` / `wcc386` (with or without .exe) with these compilers instead of starting them,
// unless CB_WCC=exe. The program calls it at startup (app/program.cpp), after x86link::install().
void install();

// One compile: the compiler's arguments (what follows its name on the command line), run in `folder`. `bodies`: the function
// bodies the caller gives as calls rather than as text (l2body.hpp), for this compile. `files`: sources and headers given in
// memory, and the object left there.
Run compile(Target target, const std::vector<std::string>& args, const std::filesystem::path& folder,
            const std::map<std::string, std::string>& environment = {}, BodySource* bodies = nullptr, MemoryFiles* files = nullptr);

}  // namespace cb::build::x86cc
