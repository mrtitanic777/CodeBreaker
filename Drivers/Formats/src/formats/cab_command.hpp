// formats/cab_command.hpp -- the `cab` command's work: list, extract and create cabinets (formats/cab.hpp), and the one-input form the Tools page runs.
//
//     codebreaker cab list <file.cab>
//     codebreaker cab extract <file.cab> <outdir> [names...]
//     codebreaker cab create <out.cab> <file-or-folder>... [--store]
//     codebreaker cab <file.cab | folder>      (a cabinet is extracted beside it; a folder becomes <folder>.cab beside it)
//
// `argv` are the words after `cab`. Results go to stdout, problems to stderr, and the return is the exit code (kExitOk, kExitFailed, kExitUsage).
#pragma once

#include <span>
#include <string>

namespace cb::formats::cab {

int run_command(std::span<const std::string> argv);

}  // namespace cb::formats::cab
