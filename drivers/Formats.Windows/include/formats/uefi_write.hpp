// formats/uefi_write.hpp -- UEFI firmware with some of its parts replaced: the inverse of uefi.hpp.
//
//     const uefi::Image image = uefi::read(chip);
//     const uefi::Rewritten made = uefi::rewrite(chip, {{*image.programs[7].place, changed_program}});
//
// Each replaced part goes back to where it was; the packed sections around it are packed again, and every size and checksum on the way out
// to the chip is made right. The image keeps its size, and what lies in the chip itself keeps its address, because other parts of a firmware
// find it by that: a part that grew must find room behind its file. Inside what is packed, the files behind it move.
//
// Nothing is signed: where a computer checks its maker's signature, it will not start what was changed. `warnings` says where that may be.
#pragma once

#include <string>
#include <vector>

#include "core/bytes.hpp"
#include "formats/uefi.hpp"

namespace cb::formats::uefi {

struct Replacement {
    Place place;     // of an Image's Node or Program
    Bytes data;      // for a program stored with a TE header: the whole PE file
};

struct Rewritten {
    Bytes image;
    std::vector<std::string> warnings;
};

// No replacements give the same image. FormatError when a part does not fit, UnsupportedError when it is packed or signed by a method there
// is no writer for. What was written is read again and compared with what it was made from: every other part must be as it was.
Rewritten rewrite(ByteView chip, std::vector<Replacement> parts);

}  // namespace cb::formats::uefi
