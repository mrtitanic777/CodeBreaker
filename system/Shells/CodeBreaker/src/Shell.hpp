// RunShell: the shell's commands, from the arguments after the program name.
#pragma once

#include <ostream>
#include <string>
#include <vector>

namespace Shell {

// Runs one command; returns the process exit code (0 ok, 1 failed, 2 bad arguments).
int RunShell(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors);

}  // namespace Shell
