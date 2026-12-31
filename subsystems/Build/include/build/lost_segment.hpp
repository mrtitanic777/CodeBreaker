// build/lost_segment.hpp -- C that makes a far pointer out of 16 bits of another far pointer: its segment is lost, and DS takes its place.
//
// The compiler takes such C without a word and the check beside the original can miss it (MNMFT_'s 5:052E compared a word at DS:0134 where
// the original has ES:[BX+134], and only one side of the comparison mattered in the runs). Whatever wrote it, the module builder does not
// trust it: the function is its instructions.
#pragma once

#include <optional>
#include <string>

namespace cb::build::lost_segment {

// The first such place in the C of one function, as it is written there; none when there is no such place. Followed: every chain of casts,
// brackets and sums between the two far pointers, a field's address, FP_OFF, and a 16-bit variable set just before. Not a place: the offset
// beside a segment of its own (MK_FP, MAKELONG), a value read through the pointer, and a word stored as a word.
std::optional<std::string> find(const std::string& c);

}  // namespace cb::build::lost_segment
