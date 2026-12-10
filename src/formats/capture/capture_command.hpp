// formats/capture/capture_command.hpp -- the `capture` command: run a program, read its decrypted image back, write a PE.
//
//     codebreaker capture <program> [args...] [--out FILE] [--wait MS] [--oep RVA]
//     codebreaker capture --pid <N> [--out FILE]
//
// `argv` are the words after `capture`; the return is the exit code.
#pragma once

#include <span>
#include <string>

namespace cb::formats::capture {

int run_command(std::span<const std::string> argv);

}  // namespace cb::formats::capture
