// The stack: the registers kept for the caller, room for what is in memory, and where everything is.
#pragma once

#include <optional>
#include <utility>
#include <vector>

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// Puts in what saves and gives back registers and makes room.
bool is_over_a_page(Unit& u);
void add_entry_and_exit(Unit& u);
// Gives every operand on the stack its address. The instructions are in their last order.
void place_operands(Unit& u);
// Behind each of these calls ESP is set again from EBP: the C does not say who takes the arguments off the stack, and in a loop the difference would grow
// into the frame. A call's place in the code, and the bytes between ESP and the return address when it has come back.
void set_stack(std::vector<Ins>& code, const std::vector<std::pair<std::size_t, int>>& lost);
// ... from EBP, of a function that keeps its frame: `above` bytes below it are taken. How many are when all has its place.
int place_from_ebp(Unit& u, int above);

// Where each of the first `count` slots, or what stands for it, is when all is in its place, and the stack of a function without EBP: for a debugger.
std::vector<codegen16::MachineCode::Home> homes_of(Unit& u, std::size_t count);
std::optional<codegen16::MachineCode::NoFrame> no_frame_of(const Unit& u);

}  // namespace cb::build::codegen32
