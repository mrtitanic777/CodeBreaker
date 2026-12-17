// ShowImage: the `open <file>` command: a file opened through its driver, with its sections and functions.
#pragma once

#include <ostream>
#include <string>
#include <vector>

namespace Shell {

// `arguments` are the command's: open <file> [--no-functions]. Returns the exit code.
int ShowImage(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors);

}  // namespace Shell
