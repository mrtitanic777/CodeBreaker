/* _sys_allocate _sys_resize _sys_release _sys_size_of _sys_check_heap _sys_shrink_heap: the heap */
#include "blocks.h"

/* The one that a pointer of this memory model leads into. */
#if defined(_M_I86SM) || defined(_M_I86MM) || defined(_M_I86TM)
#define HEAP(name) _near_##name
#define BLOCK void __near *
#else
#define HEAP(name) _far_##name
#define BLOCK void __far *
#endif

void *__cdecl _sys_allocate(size_t size, int zeroed) { return HEAP(allocate)(size, zeroed); }
void *__cdecl _sys_resize(void *block, size_t size, int in_place) { return HEAP(resize)((BLOCK)block, size, in_place); }
void __cdecl _sys_release(void *block) { HEAP(release)((BLOCK)block); }
size_t __cdecl _sys_size_of(void *block) { return HEAP(size_of)((BLOCK)block); }
int __cdecl _sys_check_heap(void) { return HEAP(check_heap)(); }
void __cdecl _sys_shrink_heap(void) { HEAP(shrink_heap)(); }
