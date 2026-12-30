// The resources of a program for Windows NT: the section .rsrc.
#pragma once

#include <cstdint>

#include "core/bytes.hpp"

namespace cb::build::linking {

// `file`: a .res file for 32 bits. `address`: where the section stands, from the program's base on.
Bytes resource_tree(ByteView file, std::uint32_t address, std::uint32_t time);

}  // namespace cb::build::linking
