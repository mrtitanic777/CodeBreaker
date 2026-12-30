// What a resource script is compiled for.
#pragma once

#include <cstdint>

namespace cb::build::rc {

struct Options {
    bool is_32 = false;             // the layout and the rules of Visual C++ 2.0's RC; else those of 1.52c's (RC 3.11)
    // A script that CodeBreaker wrote for a rebuilt module (build/resources): names stand in quotes and keep their case, and the memory words say
    // all there is to say, for an icon's group as well.
    bool is_of_module = false;
    int code_page = 1252;           // of the script's texts, in 32 bits: 1252, 65001 (UTF-8) or 28591 (Latin-1: each byte is the character of its number)
    std::uint16_t language = 0x409;
};

}  // namespace cb::build::rc
