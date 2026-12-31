/* _near_allocate _near_resize _near_release _near_size_of _near_check_heap _near_shrink_heap: the near heap, from the end of the stack on */
#include <stdlib.h>
#include "../int21/blocks.h"
#include "stack_top.h"

#define STEP 0x2000U                    /* so much more is taken from DOS at a time */
#define MOST 0xfff0U

static PIECE heap;                      /* (the only one in DGROUP) */

/* The program has its memory up to `to` in DGROUP, or not. */
static int reach(unsigned to) {
    struct registers r = {0};
    r.ax = 0x4a00;
    r.es = _psp;
    r.bx = SEGMENT_OF(&heap) - _psp + (to >> 4);
    return _int21(&r) == 0;
}

static int grow(unsigned size) {
    const unsigned at = heap == 0 ? (_dos_stack_top + 15) & ~15U : heap->end + 2;
    unsigned more;
    if (at > MOST || size > MOST - at - 16) return 0;
    more = (size + 8 + 15) & ~15U;
    if (more < STEP && STEP <= MOST - at && reach(at + STEP)) more = STEP;
    else if (!reach(at + more)) return 0;
    if (heap == 0) {
        heap = (PIECE)(void __near *)at;
        _heap_begin(heap, more);
    } else {
        _heap_extend(heap, at + more);
    }
    return 1;
}

void __near *__cdecl _near_allocate(size_t size, int zeroed) {
    void __far *block = 0;
    char __near *result, __near *at;
    if (size > MOST_IN_A_BLOCK) return 0;
    do {
        if (heap != 0) block = _heap_take(heap, size);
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
int __cdecl _near_check_heap(void) { return heap == 0 ? 1 : _heap_is_good(heap) ? 0 : 2; }

void __cdecl _near_shrink_heap(void) {
    if (heap != 0) reach(_heap_cut(heap));
}
