#pragma once
// What the linker says, in the words of Microsoft's LINK: makefiles and people know those.
#include <string>

namespace cb::build::front {

// `said`: the linker's own text; `program`: the file that was to be made.
std::string in_words_of_link(const std::string& said, const std::string& program, bool is_16);

}  // namespace cb::build::front
