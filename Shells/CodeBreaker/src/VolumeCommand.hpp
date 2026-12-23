// The volume commands: `list <file>`, every volume in a file and its files; `extract-file <file> <path> <output>`, one file
// out of a volume. Both go through Core's volume requests and the driver that claims the file.
#pragma once

#include <ostream>
#include <string>
#include <vector>

namespace Shell {

// list <file>. Returns the exit code.
int ListVolumes(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors);
// extract-file <file> <path in the volume> <output file> [--volume <n>]. Returns the exit code.
int ExtractEntry(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors);

}  // namespace Shell
