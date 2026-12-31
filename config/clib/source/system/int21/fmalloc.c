/* _fmalloc _lib_far_block: a block from the far heap, in every memory model */
#include <malloc.h>
#include "blocks.h"

/* (when Windows or DOS has no more, the near heap may have some) */
void __far *__cdecl _fmalloc(size_t size) {
    void __far *const block = _far_allocate(size == 0 ? 1 : size, 0);
    return block != 0 ? block : _near_allocate(size == 0 ? 1 : size, 0);
}

/* for _fstrdup, which is a far function */
void __far *__far __cdecl _lib_far_block(size_t size) { return _fmalloc(size); }
