// How a switch finds its case: a chain of tests, a jump through a table, or a value that parts the cases, chosen as Visual C++ 2.0 does.
#pragma once

#include <cstdint>
#include <vector>

#include "build/codegen32/unit.hpp"

namespace cb::build::codegen32 {

// One thing done on the way to the case.
struct Search {
    enum class Kind : std::uint8_t {
        Compare,      // the value with `number`
        JumpIf, Jump, Label,
        Table,        // the value less `number` through `targets`, or through `places`, which say which target
    };
    Kind kind = Kind::Compare;
    std::int32_t number = 0;
    Condition condition = Condition::Equal;
    int label = -1;
    std::vector<int> targets;
    std::vector<std::uint8_t> places;
};

// `otherwise`: the default's label. New labels are numbered from `labels` on.
std::vector<Search> plan_switch(const std::vector<codegen16::Case>& cases, int otherwise, bool with_sign, bool favour_size, int& labels);

// Labels at one place are one, and the cases' code stands in the order of their values, the default's first.
void settle_switches(codegen16::Function& function);

}  // namespace cb::build::codegen32
