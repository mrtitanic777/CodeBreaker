// A resource script compiled: the text to the bytes of a .res file.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "build/rc/options.hpp"
#include "build/rc/preprocess.hpp"
#include "core/bytes.hpp"

namespace cb::build::rc {

struct Compiled {
    std::optional<Bytes> res;               // nothing when there is a fault
    std::vector<std::string> said;          // warnings and the fault, a line each
};

// A script that went through the preprocessor, or needs none. `file` is what messages call it; `read` gives the files it names.
Compiled compile(const std::string& script, const std::string& file, const Options& options, const ReadFile& read);

}  // namespace cb::build::rc
