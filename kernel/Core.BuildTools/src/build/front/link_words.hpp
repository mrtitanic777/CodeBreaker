#pragma once
// What the linker says, in the words of Microsoft's LINK: makefiles and people know those.
#include <string>

namespace cb::build::front {

// `said`: the linker's own text; `program`: the file that was to be made, `library`: the one for those who import from it.
std::string in_words_of_link(const std::string& said, const std::string& program, bool is_16, const std::string& library = {});

// What LINK 2.50 ends with after these words; cl itself ends with 2 whatever it was.
int exit_code_of_link(const std::string& words);

}  // namespace cb::build::front
