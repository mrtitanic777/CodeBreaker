// verify/gate16/high_half16.hpp -- whether a 16-bit function's run left a result in DX, or only what happened to be there.
//
//     if (gives_high_half(body, run.path, [&](const Insn& call) { return ... })) ... the function returns four bytes
//
// The SDK declares LZSEEK with four bytes, its C returned two, and the gate compared two: it has the size from where the C has it. The declaration alone does not
// tell that the original sets DX, so the last instruction that wrote DX on the way that ran has to.
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "decompile/describe.hpp"

namespace cb::verify::gate16 {

// `way`: the function's own instructions that ran, in order, up to the return, by the addresses `body` has. True where the last one of them that wrote DX
//   - is a call whose callee gives four bytes (`gives_four`), and AX is not written after it;
//   - is CWD, or a MUL or an IMUL into DX:AX, and AX is not written after it;
//   - is any other that writes all of DX, nothing reads DX after it -- a scratch register is written to be read --, and it is no test for the jump behind it.
// A DIV leaves its remainder there, and a call whose callee gives two bytes, or is not known, whatever it had: false, as where nothing wrote DX.
bool gives_high_half(const std::vector<decompile::describe::Insn>& body, const std::vector<std::uint64_t>& way,
                     const std::function<bool(const decompile::describe::Insn&)>& gives_four);

}  // namespace cb::verify::gate16
