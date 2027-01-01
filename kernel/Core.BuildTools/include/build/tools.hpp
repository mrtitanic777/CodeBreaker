// build/tools.hpp -- our own linker inside the kernel (src/build/link) and our own assembler
// (src/build/masm), run in this process; our compiler is in own_compiler.hpp. Programs reach them through Core.dll's Bd functions (CbBuild.h).
//
// A run behaves as the program given the same arguments, in the same folder, with the same environment: the same files, the same
// messages (banner and notes on stdout, warnings and errors on stderr) and the same
// exit code (0, or 1). `environment` overrides variables for the run (INCLUDE, LIB, ...); the rest are the process's. The tools'
// file layer opens every relative name in `folder` (build/tool_folder.hpp). Any number of runs may go at once, each on its own thread: the
// state of a run is an object of its own.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "build/run_result.hpp"

namespace cb::build::tools {

using Environment = std::map<std::string, std::string>;

bool available();

// What CodeBreaker's own compiler (own_compiler.hpp), linker (build/link) and assembler are made of (a hash: tools/identity.cmake): part of the
// key of what is kept.
std::string_view own_compiler_identity();
std::string_view own_linker_identity();
std::string_view own_assembler_identity();

// One run of our own assembler, for sources in MASM's language: with the arguments of Microsoft's ML, or as our module builds call it (-q -fo=...); then its
// exit code is the number of errors.
Run assemble(const std::vector<std::string>& args, const std::filesystem::path& folder, const Environment& environment = {});

// One link.
Run link(const std::vector<std::string>& args, const std::filesystem::path& folder, const Environment& environment = {});

}  // namespace cb::build::tools
