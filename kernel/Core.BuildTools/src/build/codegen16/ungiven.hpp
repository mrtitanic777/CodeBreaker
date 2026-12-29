// A check of the generator itself: what is read from the frame has been put there.
#pragma once

#include <optional>
#include <vector>

#include "build/codegen16/tidy.hpp"
#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// A local that is read from its place in the frame though no way there puts anything in it: an earlier step lost or moved what gives it its value.
// Not those that the C itself reads so (Local::may_be_ungiven), nor those whose address is used. For code whose frame is not laid out yet.
std::optional<int> read_before_given(const Body& body, const std::vector<Local>& locals);

}  // namespace cb::build::codegen16
