/* _sys_next_block _sys_fill_heap: the heap, looked at */
#include "blocks.h"

#if defined(_M_I86SM) || defined(_M_I86MM) || defined(_M_I86TM)
#define NEXT _near_next_block
#define FILL _near_fill_heap
#else
#define NEXT _far_next_block
#define FILL _far_fill_heap
#endif

int __cdecl _sys_next_block(void _LIB_FAR *after, struct sys_block *block) {
    void __far *const next = NEXT(after);
    if (next == 0) return 0;
    block->at = next;
    block->size = _heap_size(next);
    block->is_used = _heap_is_used(next);
    return 1;
}

void __cdecl _sys_fill_heap(char value) { FILL(value); }
