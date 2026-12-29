// The frame of a function without optimization, its entry and its way out.
#pragma once

#include <vector>

#include "build/codegen16/machine.hpp"
#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// `code` with every variable's place, between entry and exit, as bytes. `in_register`: the variables that have SI or DI.
MachineCode with_frame(const Function& function, std::vector<Ins> code, const std::vector<Reg>& in_register);

}  // namespace cb::build::codegen16
