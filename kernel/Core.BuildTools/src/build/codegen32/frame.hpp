// The stack: the registers kept for the caller, room for what is in memory, and where everything is.
#pragma once

#include <optional>

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// Puts in what saves and gives back registers and makes room.
bool is_over_a_page(Unit& u);
void add_entry_and_exit(Unit& u);
// Gives every operand on the stack its address. The instructions are in their last order.
void place_operands(Unit& u);
// ... from EBP, of a function that keeps its frame: `above` bytes below it are taken. How many are when all has its place.
int place_from_ebp(Unit& u, int above);

// Where each of the first `count` slots, or what stands for it, is when all is in its place, and the stack of a function without EBP: for a debugger.
std::vector<codegen16::MachineCode::Home> homes_of(Unit& u, std::size_t count);
std::optional<codegen16::MachineCode::NoFrame> no_frame_of(const Unit& u);

}  // namespace cb::build::codegen32
