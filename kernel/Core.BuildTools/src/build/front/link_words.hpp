#pragma once
// What the linker says, in the words of Microsoft's LINK: makefiles and people know those.
#include <string>

namespace cb::build::front {

struct LinkFiles {
    std::string program;        // that was to be made
    std::string library;        // for those who import from it
    std::string exports;        // the .exp file that was used
    std::string order;          // the file of /ORDER
    // Of 16 bits:
    bool is_one_segment = false;    // a .com file
    bool is_for_windows = false;
    bool has_stack_size = false;    // LINK was told how large the stack is
};

// `said`: the linker's own text.
std::string in_words_of_link(const std::string& said, const LinkFiles& files, bool is_16);

// What LINK 2.50 ends with after these words; cl itself ends with 2 whatever it was.
int exit_code_of_link(const std::string& words);

}  // namespace cb::build::front
