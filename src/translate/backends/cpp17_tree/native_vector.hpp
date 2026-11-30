// translate/backends/cpp17_tree/native_vector.hpp -- the processor instructions a native program's code reaches that the decompiler's C writes as functions
// (`psllw(x, 8)`, `pshuflw(x, y, 0)`, `cpuid_basic_info(0)`, `rdtsc()`): what each is as C++, written into the program as the compiler's own intrinsics of <immintrin.h>.
//
//     const std::string& support = vec::support();   // the 16- and 32-byte value type (`cb_bytes<N>`) and the conversions to and from the intrinsics' types
//     const vec::Op* op = vec::find("pshuflw");        // nullptr: not an instruction this knows how to write
//     op->text                                         // its definition, to be put into the program once, before the code that calls it
//     op->imm                                          // the call's last argument is a template argument: `pshuflw<0x1b>(a, b)` (the instruction's immediate: the intrinsics want a constant)
//
// The operands are the decompiler's, as the instruction's description gives them: `psllw(dest, count)` is the destination's old value and the count (a 16-byte
// value, or a number), `pshuflw(dest, src, imm)` the destination's old value, the source and the immediate; a VEX form (`vpaddb_avx`, `vpaddb_avx2` for the 32-byte
// registers) takes its first source first. `engine.native_vector.*` runs each against the emulator's implementation of the same instruction.
#pragma once

#include <string>
#include <vector>

namespace cb::translate::cpp17tree::native::vec {

struct Op {
    std::string name;
    std::string text;   // the definition (one or more lines)
    bool imm = false;
    std::vector<int> widths;   // the registers' sizes it is written for (16, 32)
    std::vector<int> arities;   // how many vector operands a call gives (not counting the immediate), the forms the instruction takes; empty: not a vector operation
};

const std::string& support();
const Op* find(const std::string& name);
std::vector<std::string> names();

}  // namespace cb::translate::cpp17tree::native::vec
