// app/parts.hpp -- the parts this program is made of, each of which introduces its own commands (base/part.hpp).
#pragma once

#include <span>

#include "base/part.hpp"

namespace cb::app {

// Every component with a file src/part.cpp, by name: cmake/Parts.cmake finds them when the program is configured.
std::span<const cb::parts::Part* const> parts();

}  // namespace cb::app
