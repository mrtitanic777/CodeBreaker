// Which register each variable of a function with loops is in, chosen as Microsoft C 8 does: by the stretches of code that want it.
#pragma once

#include <optional>
#include <vector>

#include "build/codegen16/machine.hpp"
#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

struct RangeRegisters {
    std::vector<RegSet> homes;   // of each local its register, or 0 for none
    std::vector<Reg> order;      // the registers, that of the dearest variable first
    RegSet at_start = 0;         // those of parameters that the function begins with
};
// Nothing: the function has something this does not know yet.
std::optional<RangeRegisters> registers_by_ranges(const Function& function, const std::vector<bool>& may);

}  // namespace cb::build::codegen16
