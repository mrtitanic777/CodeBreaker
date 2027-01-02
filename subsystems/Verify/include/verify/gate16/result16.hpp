// verify/gate16/result16.hpp -- the result of a 16-bit run, as two builds agree on it.
//
//     if (!same_result(gate_result(original_trace, wide), gate_result(rebuilt_trace, wide))) ...
//
// Both checks of 16-bit functions use this: each function on its own (gate16/isolated16) and the lane (lanes/win16).
#pragma once

#include <cstdint>
#include <string_view>

#include "emulate/windows16.hpp"

namespace cb::verify::gate16 {

// A number; the function's own data selector (a leftover); none (AX as it came in); a byte (AL set).
enum class ResultKind { Absent, Number, DataSelector, NoResult, Byte };

struct GateResult {
    ResultKind kind = ResultKind::Absent;
    std::int64_t value = 0;
    bool low_word_only = false;   // four bytes, DX as it came in: SETUPX's 24:0000 answers 0Dh on a way that sets AX alone
};

// The result of a run that came back; `wide`: four bytes of it.
GateResult gate_result(const emulate::windows16::Trace16& t, bool wide);

// Whether ours does for the original's: one that sets none is matched by anything, and of a byte the low byte counts.
bool same_result(const GateResult& original, const GateResult& ours);

// Whether an instruction a run faulted on loads a segment register: a made-up selector is none there.
bool loads_segment(std::string_view insn);

}  // namespace cb::verify::gate16
