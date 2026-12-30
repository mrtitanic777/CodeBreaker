// Programs and libraries for Windows NT and 95: the PE file.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "build/link/program.hpp"
#include "core/bytes.hpp"

namespace cb::build::linking {

// Where the sections are to begin: at the next page behind the headers, with a stub of so many bytes in front.
std::uint32_t first_address(const Program& program, std::size_t stub_size);

// `stub`: the program for DOS in front, whole. `resources`: a .res file, or nothing. `time`: of the link, in seconds since 1970.
// `libraries`: their paths, for debuggers.
Bytes portable_executable(const Program& program, ByteView stub, ByteView resources, std::uint32_t time, const std::vector<std::string>& libraries = {});

}  // namespace cb::build::linking
