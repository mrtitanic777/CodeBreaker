// cl's /Fa, /FA, /Fc and /Fl: an object file as an assembler's source, in the form of Visual C++ 2.0 (32 bits) or 1.52c (16 bits).
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "build/front/listing_code.hpp"

namespace cb::build::front {

struct ListingForm {
    bool with_bytes = false;        // of the instructions, and where they stand
    bool with_source = false;       // the source's lines before what was made of them
};

struct ListingText {
    std::string source;                                                         // the source file's name, as it was given
    ListingForm form;
    int processor = 2;                                                          // 16 bits: /G0 ... /G3
    std::vector<std::string> libraries;                                         // 16 bits
    std::function<std::optional<std::string>(const std::string&)> read;         // a file of the source, for its lines
};

std::string listing_of_32(const ListedModule& module, const ListingText& text);
std::string listing_of_16(const ListedModule& module, const ListingText& text);

}  // namespace cb::build::front
