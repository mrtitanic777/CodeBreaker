// Variables of a decompiler's that stand for what is left in a register: `in_EAX` for what is there when the function is entered, `extraout_EDX` for what
// the call before it leaves. Nothing gives such a variable a value in the C, so any value would do for a compiler; the register's own is what is meant.
#pragma once

#include <optional>
#include <string_view>
#include <vector>

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

struct LeftOver {
    int reg = -1;           // EAX, ECX or EDX
    bool by_call = false;   // else by the function's caller
};
// What a variable's name says it stands for.
std::optional<LeftOver> left_over_of(std::string_view name);

struct LeftValue {
    Reg value = kNoReg;     // the variable's
    LeftOver from;
};
// Gives those that nothing else in the code gives a value what their registers hold.
void take_left_over(Unit& u, const std::vector<LeftValue>& values);

}  // namespace cb::build::codegen32
