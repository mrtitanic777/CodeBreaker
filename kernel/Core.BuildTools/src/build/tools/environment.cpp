// build/tools/environment.cpp -- see environment.hpp.
#include "build/tools/environment.hpp"

#include "core/env.hpp"
#include "core/text.hpp"

namespace cb::build::tools {

std::optional<std::string> variable(const Environment& environment, const std::string& name) {
    const std::string wanted = text::lower(name);
    const std::string* found = nullptr;
    for (const auto& [key, value] : environment)
        if (text::lower(key) == wanted) found = &value;   // (of two spellings the last)
    return found != nullptr ? *found : env::inherited(name);
}

}  // namespace cb::build::tools
