// A long in DX:AX shifted by instructions on its words, as Microsoft C 8 does it for speed: written by lower.cpp, and known again by longs_of_386.cpp,
// where the 80386 has one instruction for it.
#pragma once

#include <vector>

#include "build/codegen16/machine.hpp"

namespace cb::build::codegen16 {

// By a number of 2 to 15.
std::vector<Ins> shifted_by(int n, bool left, bool with_sign);
// CL times, one at a time. `again` and `end` are the labels of the loop.
std::vector<Ins> shifted_by_cl(bool left, bool with_sign, int again, int end);
// The bits of DX:AX moved round, one place at a time, as often as CL says: `end` is where it goes on when that may be never, else -1.
std::vector<Ins> rotated_by_cl(bool left, int again, int next, int end);

}  // namespace cb::build::codegen16
