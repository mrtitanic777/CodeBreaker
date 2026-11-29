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

#include <set>
#include <string>

#include "core/json_fwd.hpp"
#include "decompile/calls16.hpp"

namespace cb::decompile::farptr16 {

// The function's far pointers put together from their own two words, as the pointers, and a far pointer's word read alone as FP_SEG(p)
// / FP_OFF(p) (the header defines them, the same expressions); how many.
int join(Json& doc);

// A far pointer the function is passed as two words -- parameters aN (the offset) and aN+1 (the segment) beside each other on the
// stack, numbers of a word each, that it uses together as a far pointer (MK_FP(aN+1, aN + n), or the two words of a pointer it passes
// on to a Windows function that `known` declares) and never stores into or takes the address of -- as one far pointer parameter aN of
// four bytes in their place (the same stack, the same callers); a use of one word alone reads it from the pointer ((int)aN, the
// segment (int)((DWORD)aN >> 16)), which join and calls16 then write as the pointer. How many pairs.
// A function the module's own code calls (`called`: by name) keeps its words: its callers pass them as two.
int merge_parameters(Json& doc, const calls16::Signatures* known = nullptr, const std::set<std::string>* called = nullptr);
// The functions a function's tree calls by name, added to `out`.
void callees(const Json& doc, std::set<std::string>& out);

}  // namespace cb::decompile::farptr16
