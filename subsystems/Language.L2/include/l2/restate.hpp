// l2/restate.hpp -- what a rule set gives a back end: units of one language restated in the shape of another (docs/design/languages.md, part 1), and
// the runtime files they need. A back end takes a Restater and does not know whose rules it is.
#pragma once

#include <functional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "core/arena.hpp"
#include "l2/ir.hpp"

namespace cb::translate::l2 {

struct Restated {
    std::vector<ir::Node*> units;   // in the arena given
    std::set<std::string> runtime;  // the runtime files the units use, by name ("JavaRt", "JavaCollections" ...)
};
using Restater = std::function<Restated(Arena& arena, std::span<ir::Node* const> units)>;

}  // namespace cb::translate::l2
