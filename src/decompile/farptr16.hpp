// decompile/farptr16.hpp -- a far pointer the decompiler took apart and put together again, written as the pointer.
//
//     const int joined = farptr16::join(doc);   // doc (one function's L2) edited in place
//
// The decompiler reads a far pointer kept in four bytes (a global, a local, a long) as its two words and builds the address again from
// them: `MK_FP((int)((DWORD)p >> 16), (int)p + n)` -- the segment is the high word, the offset the low word plus a number of bytes.
// That is the pointer plus those bytes: `(BYTE __far *)p + n` (Watcom's far pointer arithmetic changes the offset alone, as MK_FP's
// does). Where the offset is the low word alone it is the pointer itself. The pointer keeps the type the MK_FP was read as.
//
// A pass on each function's L2 tree before the C back end writes it (decompiler.c_from_l2), after globals16 and calls16.
#pragma once

#include "core/json_fwd.hpp"

namespace cb::decompile::farptr16 {

// The function's far pointers put together from their own two words, as the pointers; how many.
int join(Json& doc);

}  // namespace cb::decompile::farptr16
