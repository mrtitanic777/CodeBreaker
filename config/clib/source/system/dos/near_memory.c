/* _near_allocate _near_resize _near_release _near_size_of _near_check_heap _near_shrink_heap _near_heap _near_room: the near heap, from the end of the stack on */
#include <malloc.h>
#include "../int21/blocks.h"
#include "stack_top.h"

#define STEP ((_amblksiz + 15) & ~15U)  /* it grows by so much, if not more is needed */

PIECE _near_heap = 0;                   /* (the only one in DGROUP) */

#define HEAD 8                          /* the most that a piece needs beside a block */

/* Where the heap ends now, or would begin. */
static unsigned its_end(void) { return _near_heap == 0 ? (_dos_stack_top + 15) & ~15U : _near_heap->end + 2; }

static int grow(unsigned size) {
    const unsigned at = its_end();
    unsigned more = (size + HEAD + 15) & ~15U;
    if (size > _near_room()) return 0;
    if (more < STEP) more = STEP <= _dos_data_end - at ? STEP : _dos_data_end - at;
    if (_near_heap == 0) {
        _near_heap = (PIECE)(void __near *)at;
        _heap_begin(_near_heap, more);
    } else {
        _heap_extend(_near_heap, at + more);
    }
    return 1;
}

void __near *__cdecl _near_allocate(size_t size, int zeroed) {
    void __far *block = 0;
    char __near *result, __near *at;
    if (size > MOST_IN_A_BLOCK) return 0;
    do {
        if (_near_heap != 0) block = _heap_take(_near_heap, size);
    } while (block == 0 && grow(size));
    result = (char __near *)OFFSET_OF(block);
    if (zeroed && block != 0)
        for (at = result; size-- > 0;) *at++ = 0;
    return result;
}

void __near *__cdecl _near_resize(void __near *block, size_t size, int in_place) {
    const char __near *from = block;
    char __near *to;
    void __near *other;
    size_t has;
    if (size > MOST_IN_A_BLOCK) return 0;
    if (_heap_change(block, size)) return block;
    if (in_place) return 0;
    other = _near_allocate(size, 0);
    if (other == 0) return 0;
    to = other;
    for (has = _heap_size(block); has > 0; --has) *to++ = *from++;
    _heap_give(block);
    return other;
}

void __cdecl _near_release(void __near *block) { _heap_give(block); }
size_t __cdecl _near_size_of(void __near *block) { return _heap_size(block); }
int __cdecl _near_check_heap(void) { return _near_heap == 0 ? 1 : _heap_is_good(_near_heap) ? 0 : 2; }

/* (the program keeps the rest of its data segment, as it had it from the beginning) */
void __cdecl _near_shrink_heap(void) {
    if (_near_heap != 0) _heap_cut(_near_heap);
}

unsigned __cdecl _near_room(void) {
    const unsigned at = its_end();
    return at < _dos_data_end && _dos_data_end - at > HEAD ? _dos_data_end - at - HEAD : 0;
}
