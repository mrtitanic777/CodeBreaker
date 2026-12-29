// The processor's registers given to the values of a 16-bit function (lower.hpp).
#pragma once

#include <vector>

#include "build/codegen16/kept.hpp"
#include "build/codegen16/lower.hpp"

namespace cb::build::codegen16 {

// Which registers hold something that is still wanted after each instruction.
class Liveness {
public:
    Liveness(const std::vector<Ins>& code, int labels, std::size_t registers);
    bool after(std::size_t ins, Reg r) const { return (row(ins)[r / 64] >> (r % 64) & 1) != 0; }
    const std::uint64_t* row(std::size_t ins) const { return &after_[ins * words_]; }
    std::size_t words() const { return words_; }

private:
    std::size_t words_;
    std::vector<std::uint64_t> after_;
};

// The same for one register after one instruction: the ways from there are followed until they read or write it.
bool is_wanted_after(const std::vector<Ins>& code, std::size_t ins, Reg r);

struct Allocated {
    bool done = false;
    std::vector<Reg> for_frame;   // not done: the values that could be kept in the frame to make room, the one needed longest first
    std::vector<Reg> given;       // done: the register each virtual one has
};

// Gives every virtual register one of the processor's and puts it into the code. `wanted`: the locals in registers, the most wanted first.
// `kept`: what decides between those that calls leave only SI and DI for.
Allocated allocate(Lowered& function, const std::vector<int>& wanted, const Kept& kept);

}  // namespace cb::build::codegen16
