// Object files in Intel's format (OMF).
#pragma once

#include <string>

#include "build/link/object_module.hpp"

namespace cb::build::linking {

bool is_omf(ByteView file);
// The module that begins the bytes. `file`: what messages and the map call it.
ObjectModule read_omf(ByteView bytes, const std::string& file);

}  // namespace cb::build::linking
