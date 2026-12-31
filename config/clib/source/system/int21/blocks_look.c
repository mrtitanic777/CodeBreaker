/* _heap_next _heap_is_used _heap_fill: the blocks in a piece of a segment, one after the other */
#include "blocks.h"

#define WORD_BEFORE(block) (((unsigned __far *)(block))[-1])

/* Null for `after`: the first one. Null: there is none left. */
void __far *__cdecl _heap_next(PIECE piece, void __far *after) {
    char __far *const block = after == 0 ? (char __far *)(piece + 1) + 2 : (char __far *)after + _heap_size(after) + 2;
    return OFFSET_OF(block) - 2 == piece->end ? (void __far *)0 : block;
}

int __cdecl _heap_is_used(void __far *block) { return WORD_BEFORE(block) & 1; }

void __cdecl _heap_fill(PIECE piece, char value) {
    char __far *block = 0;
    while ((block = _heap_next(piece, block)) != 0)
        if (!_heap_is_used(block)) {
            unsigned i;
            for (i = _heap_size(block); i-- > 0;) block[i] = value;
        }
}
