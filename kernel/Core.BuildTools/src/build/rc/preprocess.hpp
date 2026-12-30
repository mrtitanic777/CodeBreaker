// The preprocessor of C over a resource script.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "build/rc/options.hpp"
#include "core/bytes.hpp"

namespace cb::build::rc {

// A file by the name the script has for it; nothing when it is not there.
using ReadFile = std::function<std::optional<Bytes>(const std::string& name)>;

struct Preprocessing {
    std::vector<std::string> definitions;   // `NAME` or `NAME=text`
    std::vector<std::string> folders;       // where #include looks, besides beside the script
};
// The preprocessor of C over the script, as RC has it: only the directives of .h and .c files count, RC_INVOKED is defined.
struct Preprocessed {
    std::optional<std::string> text;
    std::vector<std::string> said;
};
Preprocessed preprocess(const std::string& script, const std::string& file, const Preprocessing& how, const Options& options, const ReadFile& read);

}  // namespace cb::build::rc
