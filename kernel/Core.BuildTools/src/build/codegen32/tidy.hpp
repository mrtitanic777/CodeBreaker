// What is done to the instructions before the registers are chosen.
#pragma once

#include "build/codegen32/flow.hpp"

namespace cb::build::codegen32 {

// Whether what one writes to memory may be read by the other. (`slots` whose address is used are reached through pointers too.)
bool may_overlap(const Unit& u, const Operand& a, int a_size, const Operand& b, int b_size);

// Values that have nothing to do with each other get registers of their own, copies and repeated loads are used where they are at hand, what nothing
// reads goes, and a parameter is loaded where it is first used.
void tidy(Unit& u);

void drop_unread(Unit& u);
void drop_jumps(Unit& u);

}  // namespace cb::build::codegen32
