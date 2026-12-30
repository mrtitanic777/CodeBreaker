// The statements with a block of their own, each made the bytes of its resource. The reader stands behind the name, the kind and the memory words.
#pragma once

#include "build/rc/reader.hpp"
#include "build/rc/resource_file.hpp"
#include "core/bytes.hpp"

namespace cb::build::rc {

// LANGUAGE, VERSION or CHARACTERISTICS, which 32 bits have before a block, too: read into `heading`, true when there was one.
bool read_heading(Reader& in, Heading& heading);

Bytes dialog(Reader& in, Heading& heading);
Bytes dialog_ex(Reader& in, Heading& heading);
Bytes menu(Reader& in, Heading& heading);
Bytes menu_ex(Reader& in, Heading& heading);
Bytes accelerators(Reader& in, Heading& heading);
Bytes version_info(Reader& in);

}  // namespace cb::build::rc
