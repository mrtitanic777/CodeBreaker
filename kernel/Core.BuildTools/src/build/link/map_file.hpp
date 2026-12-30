// The map: a text that says where everything of a program came to stand.
#pragma once

#include <string>
#include <vector>

#include "build/link/library.hpp"
#include "build/link/program.hpp"

namespace cb::build::linking {

std::string map_file(const Program& program, const std::string& output, const std::vector<Library>& libraries);

}  // namespace cb::build::linking
