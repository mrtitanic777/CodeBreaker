// build/tools/environment.hpp -- the variables a run of a tool sees.
#pragma once

#include <optional>
#include <string>

#include "build/tools.hpp"

namespace cb::build::tools {

// The variable of that name: the run's (names are compared without case), else the process's.
std::optional<std::string> variable(const Environment& environment, const std::string& name);

}  // namespace cb::build::tools
