/* _halloc _hfree: a block that may be larger than a segment, all 0 */
#include <malloc.h>
#include "blocks.h"

#define SEGMENT 0x10000L

/* No member may lie on both sides of the end of a segment. Up to two segments the first one can begin where one ends there; beyond, only sizes that are
   a power of 2 fit. */
void __huge *__cdecl _halloc(long count, size_t size) {
    unsigned long bytes;
    unsigned first = 0, segment;
    if (count <= 0 || size == 0) return 0;
    if ((unsigned long)count > 0xffffffffUL / size) return 0;
    bytes = (unsigned long)count * size;
    if (bytes > SEGMENT && (size & (size - 1)) != 0) {
        first = (unsigned)(SEGMENT % size);
        bytes += first;
        if (bytes > 2 * SEGMENT) return 0;
    }
    segment = _heap_huge(bytes);
    return segment == 0 ? 0 : (void __huge *)FAR_POINTER(segment, first);
}

void __cdecl _hfree(void __huge *block) {
    if (block != 0) _heap_release_segment(SEGMENT_OF(block));
}
