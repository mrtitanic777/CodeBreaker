// build/tools.hpp -- the C compilers and the linker inside the kernel, OpenWatcom's wcc, wcc386 and wlink, built from their own source
// (src/build/x86cc, src/build/x86link), and our own assembler (src/build/masm), run in this process. Programs reach them through Core.dll's Bd functions (CbBuild.h).
//
// A run behaves as the program given the same arguments, in the same folder, with the same environment: the same files, the same
// messages (banner and notes on stdout, warnings and errors on stderr, as the drivers split them: watcom/c/idedrv.c) and the same
// exit code (0, or 1). `environment` overrides variables for the run (INCLUDE, WATCOM, ...); the rest are the process's. The tools'
// file layer opens every relative name in `folder` (build/tool_folder.hpp). Any number of runs may go at once, each on its own thread: a
// compile's state is an object of its own (run/cbrun.hpp), and so is an assembler's (masm/assembler.hpp); a link's belongs to its thread (link/run_state.hpp).
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "build/run_result.hpp"
#include "build/x86cc/l2body.hpp"

namespace cb::build::tools {

using Environment = std::map<std::string, std::string>;

enum class Compiler { I86, I386 };

bool available();

// What the compilers are made of (a hash of build/x86cc: identity.cmake): part of a cached compile's key. "" where there are none.
std::string_view compilers_identity();
// ... and of CodeBreaker's own compiler (own_compiler.hpp), linker (build/link) and assembler: tools/identity.cmake.
std::string_view own_compiler_identity();
std::string_view own_linker_identity();
std::string_view own_assembler_identity();

// One compile. `bodies`: the function bodies the caller gives as calls rather than as text (l2body.hpp).
Run compile(Compiler compiler, const std::vector<std::string>& args, const std::filesystem::path& folder, const Environment& environment = {},
            x86cc::BodySource* bodies = nullptr);

// One run of our own assembler, for sources in MASM's language: with the arguments of Microsoft's ML, or as our module builds call it (-q -fo=...); then its
// exit code is the number of errors.
Run assemble(const std::vector<std::string>& args, const std::filesystem::path& folder, const Environment& environment = {});

// One link.
Run link(const std::vector<std::string>& args, const std::filesystem::path& folder, const Environment& environment = {});

// The link on this thread crashed: its state is left where it is (freeing it could crash again) and the next one starts on a new one.
void abandon_link();

}  // namespace cb::build::tools
