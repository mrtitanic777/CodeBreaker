// The language that links are written in: `format windows dll name a.dll file a.obj, b.obj option map`.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "build/link/plan.hpp"
#include "core/bytes.hpp"

namespace cb::build::linking {

using ReadFile = std::function<std::optional<Bytes>(const std::string& name)>;

// `text` may name further files of directives with @.
Plan read_directives(const std::string& text, const ReadFile& read);

}  // namespace cb::build::linking
