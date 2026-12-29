// Where the pieces of a function's code are put, and what they share.
#pragma once

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// A piece that only one jump leads to is put in that jump's place.
void move_to_jumps(Unit& u);
// Pieces that go on at the same label and end in the same instructions have those once. (For size, when the registers are chosen.)
void share_ends(Unit& u);
// For speed: a jump to where the function returns is a return.
void return_in_place(Unit& u);

}  // namespace cb::build::codegen32
