// When there are more values than registers: one of them kept in the frame, and fetched for each instruction that uses it.
#pragma once

#include "build/codegen16/lower.hpp"

namespace cb::build::codegen16 {

// `value`, a register that waits for one of the processor's, put into the frame as `local`.
void put_in_frame(Lowered& function, Reg value, int local);

}  // namespace cb::build::codegen16
