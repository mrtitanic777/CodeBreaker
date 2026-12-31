/* _ncalloc _nrealloc _nfree _nmsize _nexpand _nheapmin _nheapchk _nstrdup: the near heap, in every memory model */
#include <malloc.h>
#include <string.h>
#include "blocks.h"

void __near *__cdecl _ncalloc(size_t count, size_t size) {
    if (size != 0 && count > (size_t)-1 / size) return 0;
    size *= count;
    return _near_allocate(size == 0 ? 1 : size, 1);
}

void __near *__cdecl _nrealloc(void __near *block, size_t size) {
    if (block == 0) return _nmalloc(size);
    if (size == 0) {
        _near_release(block);
        return 0;
    }
    return _near_resize(block, size, 0);
}

void __cdecl _nfree(void __near *block) {
    if (block != 0) _near_release(block);
}

size_t __cdecl _nmsize(void __near *block) { return _near_size_of(block); }
void __near *__cdecl _nexpand(void __near *block, size_t size) { return _near_resize(block, size == 0 ? 1 : size, 1); }

int __cdecl _nheapmin(void) {
    _near_shrink_heap();
    return 0;
}

int __cdecl _nheapchk(void) {
    static const int said[] = {_HEAPOK, _HEAPEMPTY, _HEAPBADNODE};
    return said[_near_check_heap()];
}

char __near *__far __cdecl _nstrdup(const char __far *text) {
    size_t length = 0;
    char __near *copy;
    if (text == 0) return 0;
    while (text[length++] != 0) {}
    copy = _nmalloc(length);
    if (copy == 0) return 0;
    while (length-- > 0) copy[length] = text[length];
    return copy;
}
