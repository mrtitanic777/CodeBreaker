// Object files in Intel's format (OMF).
#pragma once

#include <string>

#include "build/link/object_module.hpp"

namespace cb::build::linking {

bool is_omf(ByteView file);
// The module that begins the bytes. `file`: what messages and the map call it.
// How long the module at the beginning of `bytes` is; 0: there is none.
std::size_t omf_size(ByteView bytes);
ObjectModule read_omf(ByteView bytes, const std::string& file);

}  // namespace cb::build::linking
