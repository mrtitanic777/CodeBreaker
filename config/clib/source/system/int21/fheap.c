/* _fcalloc _frealloc _ffree _fmsize _fexpand _fheapmin _fheapchk: the far heap, in every memory model */
#include <malloc.h>
#include "blocks.h"

/* _fmalloc may have given a block of the near heap. */
static char here;
#define IS_NEAR(block) (SEGMENT_OF(block) == SEGMENT_OF(&here))

void __far *__cdecl _fcalloc(size_t count, size_t size) {
    void __far *block;
    if (size != 0 && count > (size_t)-1 / size) return 0;
    size *= count;
    if (size == 0) size = 1;
    block = _far_allocate(size, 1);
    return block != 0 ? block : _near_allocate(size, 1);
}

void __far *__cdecl _frealloc(void __far *block, size_t size) {
    void __near *there;
    if (block == 0) return _fmalloc(size);
    if (size == 0) {
        _ffree(block);
        return 0;
    }
    if (!IS_NEAR(block)) return _far_resize(block, size, 0);
    there = _near_resize((void __near *)OFFSET_OF(block), size, 0);
    return there != 0 ? there : (void __far *)0;
}

void __cdecl _ffree(void __far *block) {
    if (block == 0) return;
    if (IS_NEAR(block)) _near_release((void __near *)OFFSET_OF(block));
    else _far_release(block);
}

size_t __cdecl _fmsize(void __far *block) { return IS_NEAR(block) ? _near_size_of((void __near *)OFFSET_OF(block)) : _far_size_of(block); }

void __far *__cdecl _fexpand(void __far *block, size_t size) {
    if (size == 0) size = 1;
    if (!IS_NEAR(block)) return _far_resize(block, size, 1);
    return _near_resize((void __near *)OFFSET_OF(block), size, 1) != 0 ? block : (void __far *)0;
}

int __cdecl _fheapmin(void) {
    _far_shrink_heap();
    return 0;
}

int __cdecl _fheapchk(void) {
    static const int said[] = {_HEAPOK, _HEAPEMPTY, _HEAPBADNODE};
    return said[_far_check_heap()];
}
