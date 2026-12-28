// How a switch finds its case: a chain of tests, a jump through a table, or a value that parts the cases in two, chosen as Microsoft C 8 does.
#pragma once

#include <cstdint>
#include <vector>

#include "build/codegen16/machine.hpp"
#include "build/codegen16/tree.hpp"

namespace cb::build::codegen16 {

// One thing done on the way to the case; the value is in a register that is changed on the way.
struct Search {
    enum class Kind : std::uint8_t {
        Take,         // `number` is taken off
        Compare,      // with `number`
        TestBits,     // those of `number`
        ShiftRight,   // by `number`
        DivideBy,     // `number`; what is left over is compared with 0
        JumpIf, Jump, Label,
        Table,        // jump through `targets`, one for each value from 0; `scaled`: the value is twice the place already
    };
    Kind kind;
    std::int32_t number = 0;
    bool of_byte = false;           // only the low byte: the high one is 0
    bool for_range = false;         // Take: its flags are used as those of a comparison
    bool scaled = false;
    Condition condition = Condition::Equal;
    int label = -1;
    std::vector<int> targets;
};

// `cases` on 2 bytes, `otherwise` the default's label; new labels are numbered from `labels` on.
std::vector<Search> plan_switch(const std::vector<Case>& cases, int otherwise, bool with_sign, bool favour_size, int& labels);

// Every switch: labels at one place are one, cases that go where the default goes are left out, and the cases' code stands in the order of
// their values, the default's first.
void settle_switches(Function& function);

}  // namespace cb::build::codegen16
