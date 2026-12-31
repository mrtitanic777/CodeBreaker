// The linker of our own: objects and libraries become a program.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "build/run_result.hpp"

namespace cb::build::linking {

using Run = tools::Run;             // the exit code, what was said, what was said of faults

// `arguments`: directives (directives.hpp), as x86link takes them. Files are found from `folder` on, libraries also in
// `library_folders`, behind those that the directives name.
Run link(const std::vector<std::string>& arguments, const std::filesystem::path& folder, const std::vector<std::string>& library_folders = {});

}  // namespace cb::build::linking
