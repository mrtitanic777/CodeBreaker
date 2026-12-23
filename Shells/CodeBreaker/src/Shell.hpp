// RunShell: the shell's commands, from the arguments after the program name.
#pragma once

#include <ostream>
#include <string>
#include <vector>

namespace Shell {

// The commands RunShell has, but help: CodeBreaker.exe adds each to its command table.
inline constexpr const char* Commands[] = {"open",       "disasm",  "list",      "extract-file",
                                           "processors", "drivers", "namespace", "version"};

// Runs one command; returns the process exit code (0 ok, 1 failed, 2 bad arguments).
int RunShell(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors);

}  // namespace Shell
