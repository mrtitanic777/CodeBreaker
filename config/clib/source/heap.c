/* malloc calloc realloc free _msize _expand _heapmin _heapchk: the heap */
#include <malloc.h>
#include "library.h"

/* (errno stays as it is when there is no memory, as with Microsoft's) */
void *__cdecl malloc(size_t size) { return _sys_allocate(size == 0 ? 1 : size, 0); }

void *__cdecl calloc(size_t count, size_t size) {
    if (size != 0 && count > (size_t)-1 / size) return 0;
    size *= count;
    return _sys_allocate(size == 0 ? 1 : size, 1);
}

void __cdecl free(void *block) {
    if (block != 0) _sys_release(block);
}

void *__cdecl realloc(void *block, size_t size) {
    if (block == 0) return malloc(size);
    if (size == 0) {
        free(block);
        return 0;
    }
    return _sys_resize(block, size, 0);
}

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
