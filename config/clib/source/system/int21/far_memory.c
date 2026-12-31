/* _far_allocate _far_resize _far_release _far_size_of _far_check_heap _far_shrink_heap _far_heap: the far heap */
#include <malloc.h>
#include "blocks.h"

#define STEP ((_amblksiz + 15) & ~15U)  /* a segment grows by so much, if not more is needed */
#define MOST 0xfff0U
#define HEAD (sizeof(struct piece) + 4) /* and the words of the first block and the last */
#define PIECE_AT(segment) ((PIECE)FAR_POINTER(segment, 0))

unsigned _far_heap = 0;

/* The size of a segment that has this one and `size` bytes more. */
static unsigned larger(unsigned has, unsigned size) {
    unsigned to;
    if (size > MOST - has) return 0;
    to = (has + size + 15) & ~15U;
    if (to < has || to > MOST) return 0;
    if (to - has < STEP) to = MOST - has < STEP ? MOST : has + STEP;
    return to;
}

void __far *__cdecl _far_allocate(size_t size, int zeroed) {
    unsigned segment;
    void __far *block = 0;
    if (size > MOST_IN_A_BLOCK) return 0;
    for (segment = _far_heap; segment != 0 && block == 0; segment = PIECE_AT(segment)->next) block = _heap_take(PIECE_AT(segment), size);
    for (segment = _far_heap; segment != 0 && block == 0; segment = PIECE_AT(segment)->next) {
        const unsigned to = larger(PIECE_AT(segment)->end + 2, size + 4);
        if (to == 0 || !_heap_resize_segment(segment, to)) continue;
        _heap_extend(PIECE_AT(segment), to);
        block = _heap_take(PIECE_AT(segment), size);
    }
    if (block == 0) {
        unsigned bytes = larger(0, size + HEAD);
        segment = _heap_segment(bytes);
        if (segment == 0) {             /* (without what is for later) */
            bytes = (size + HEAD + 15) & ~15U;
            segment = _heap_segment(bytes);
            if (segment == 0) return 0;
        }
        _heap_begin(PIECE_AT(segment), bytes);
        PIECE_AT(segment)->next = _far_heap;
        _far_heap = segment;
        block = _heap_take(PIECE_AT(segment), size);
    }
    if (zeroed && block != 0) {
        char __far *at = block;
        while (size-- > 0) *at++ = 0;
    }
    return block;
}

void __far *__cdecl _far_resize(void __far *block, size_t size, int in_place) {
    const char __far *from = block;
    char __far *to;
    size_t has;
    void __far *other;
    if (size > MOST_IN_A_BLOCK) return 0;
    if (_heap_change(block, size)) return block;
    if (in_place) return 0;
    other = _far_allocate(size, 0);
    if (other == 0) return 0;
    to = other;
    for (has = _heap_size(block); has > 0; --has) *to++ = *from++;
    _heap_give(block);
    return other;
}

void __cdecl _far_release(void __far *block) { _heap_give(block); }
size_t __cdecl _far_size_of(void __far *block) { return _heap_size(block); }

int __cdecl _far_check_heap(void) {
    unsigned segment;
    for (segment = _far_heap; segment != 0; segment = PIECE_AT(segment)->next)
        if (!_heap_is_good(PIECE_AT(segment))) return 2;
    return _far_heap == 0;
}

/* A segment with nothing in use goes back to the system. */
void __cdecl _far_shrink_heap(void) {
    unsigned before = 0, segment = _far_heap, next;
    for (; segment != 0; segment = next) {
        const unsigned size = _heap_cut(PIECE_AT(segment));
        next = PIECE_AT(segment)->next;
        if (size <= 16) {
            if (before == 0) _far_heap = next;
            else PIECE_AT(before)->next = next;
            _heap_release_segment(segment);
            continue;
        }
        _heap_resize_segment(segment, size);
        before = segment;
    }
}
