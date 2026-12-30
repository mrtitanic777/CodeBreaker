// The linker of our own: objects and libraries become a program.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "build/run_result.hpp"

namespace cb::build::linking {

using Run = tools::Run;             // the exit code, what was said, what was said of faults

// `arguments`: directives (directives.hpp), as x86link takes them. Files are found from `folder` on.
Run link(const std::vector<std::string>& arguments, const std::filesystem::path& folder);

// Whether the directives are written right and name a format that this linker makes. (OS/2, NetWare, ELF and others are left to x86link.)
bool understands(const std::vector<std::string>& arguments, const std::filesystem::path& folder);

}  // namespace cb::build::linking
