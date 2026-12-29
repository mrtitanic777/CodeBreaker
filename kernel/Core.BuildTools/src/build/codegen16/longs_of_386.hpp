// The 80386's instructions on 32 bits, for the longs and far pointers of a function whose code is finished: `mov ax,[g]; mov dx,[g+2]; add ax,[h]; adc dx,[h+2]`
// is `mov eax,[g]; add eax,[h]`.
//
// Microsoft C 8 has the same words' code for /G2 and /G3, and joins two instructions on words that stand together as the last thing. So does this: every
// function is right without it, and what it does not know stays as it is.
#pragma once

#include "build/codegen16/tidy.hpp"

namespace cb::build::codegen16 {

// `g *= h` of longs is `g = g * h`: Microsoft C does not have the library change memory by its address when the 80386 can do the work.
void store_what_changes(Function& function);

// With /Ox: finds the quotients of longs that are stored in a word of memory or compared as a word. Microsoft C leaves what those are divided by on the stack.
void find_late_divisors(Function& function);

// The code has its frame: every memory operand's place is known, and no pass after this one looks at single words.
void join_words(Body& body, bool favour_size);

}  // namespace cb::build::codegen16
