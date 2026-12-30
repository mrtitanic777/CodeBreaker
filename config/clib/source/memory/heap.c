/* _msize _expand _heapmin _heapchk: the heap, but for the standard functions */
#include <malloc.h>
#include "../library.h"

void *__cdecl _expand(void *block, size_t size) { return _sys_resize(block, size == 0 ? 1 : size, 1); }

size_t __cdecl _msize(void *block) { return _sys_size_of(block); }

int __cdecl _heapmin(void) {
    _sys_shrink_heap();
    return 0;
}

int __cdecl _heapchk(void) {
    static const int said[] = {_HEAPOK, _HEAPEMPTY, _HEAPBADNODE};
    return said[_sys_check_heap()];
}
