// A 16-bit function's tree as instructions. Values are in registers still to be given (allocate.hpp); a local or a parameter is in its place in
// the frame, or in a register when `in_register` says so.
#pragma once

#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

#include "build/codegen16/machine.hpp"

namespace cb::build::codegen16 {

// Thrown for what the generator does not know yet; generate() catches it.
class NotYet : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct Virtual {
    RegSet allowed = kWords;
    Reg like = kNoReg;       // the register it would best have, or the virtual one it is a copy of
    int local = -1;          // the local it holds
    bool in_frame = false;   // it holds a value of the frame for one instruction (spill.hpp)
};

struct Lowered {
    std::vector<Ins> code;
    std::vector<Virtual> virtuals;   // register kFirstVirtual + n is the nth
    int labels = 0;
};

// The locals whose address goes nowhere: only the function itself changes them.
std::vector<bool> has_no_address(const Function& function);
// Which locals may be in registers at all: of 1 or 2 bytes, and their address goes nowhere.
std::vector<bool> can_be_in_register(const Function& function);

// `homes`: of each local in a register, which ones it may be.
Lowered lower(const Function& function, const std::vector<bool>& in_register, const std::vector<RegSet>& homes);

}  // namespace cb::build::codegen16
