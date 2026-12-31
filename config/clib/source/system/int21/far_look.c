/* _far_next_block _far_fill_heap: the far heap, looked at */
#include "blocks.h"

void __far *__cdecl _far_next_block(void __far *after) {
    unsigned segment = after == 0 ? _far_heap : SEGMENT_OF(after);
    void __far *block = 0;
    for (; segment != 0 && block == 0; segment = ((PIECE)FAR_POINTER(segment, 0))->next, after = 0) block = _heap_next((PIECE)FAR_POINTER(segment, 0), after);
    return block;
}

void __cdecl _far_fill_heap(char value) {
    unsigned segment;
    for (segment = _far_heap; segment != 0; segment = ((PIECE)FAR_POINTER(segment, 0))->next) _heap_fill((PIECE)FAR_POINTER(segment, 0), value);
}
