// A frame that a routine makes: Windows 1's own programs have one for near functions and one for far ones, in the segment of those that call it.
//
// The function begins with a near call of it and two bytes behind the call: the words of its variables, and the words of arguments it takes off the
// stack. The routine checks the stack and makes the usual frame (a far one's: BP is odd where it is pushed, and DS lies above the variables and is set from
// AX), puts SI and DI below the variables, and the number of bytes to take off, and calls what is behind the two bytes. So the function saves neither
// SI nor DI, and ends with a near return, a far one too, with SP as it was behind the two bytes; the routine does the rest. AX and DX come through.
#pragma once

#include "build/codegen16/machine.hpp"
#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

class HelperFrame {
public:
    // Throws NotYet for a function the routine can't make a frame for.
    explicit HelperFrame(const Function& function);

    // How far the variables begin below BP: a far function's DS is there.
    static std::int32_t above_variables(const Function& function) { return function.far_code ? 2 : 0; }
    // The call with its two bytes; `room`: the bytes of variables, an even number.
    Ins way_in(std::int32_t room) const;
    // What sets SP back to where it was at the way in's end.
    Ins stack_back(std::int32_t room) const;
    static Ins way_out();

private:
    const Function& function_;
};

}  // namespace cb::build::codegen16
