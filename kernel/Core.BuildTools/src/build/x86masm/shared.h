// build/x86masm/shared.h -- what the assembler has in common with the inline assembler of the C compilers (build/x86cc/asm), read from
// there: the kinds of operands, the numbers of the object format, and the patches for floating point.
#pragma once

#include "build/x86masm/base.h"

namespace cb_wasm {

#include "build/x86cc/asm/asmopnds.h"
#include "build/x86cc/support/fppatch.h"
#include "build/x86cc/support/pcobj.h"

}  // namespace cb_wasm
