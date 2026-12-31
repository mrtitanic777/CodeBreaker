/* _sys_allocate _sys_resize _sys_release _sys_size_of _sys_check_heap _sys_shrink_heap: the heap */
#include "win16.h"

/* Windows' own near heap. What is fixed (0) has its address as the number that Windows knows it by. */
unsigned __far __pascal LocalAlloc(unsigned flags, unsigned size);
unsigned __far __pascal LocalReAlloc(unsigned block, unsigned size, unsigned flags);
unsigned __far __pascal LocalFree(unsigned block);
unsigned __far __pascal LocalSize(unsigned block);
unsigned __far __pascal LocalCompact(unsigned size);
#define ZEROED 0x40
#define MAY_MOVE 0x02                   /* (when it is made larger: to another place) */
#define NEAR(pointer) ((unsigned)(void __near *)(pointer))

static int used;

void *__cdecl _sys_allocate(size_t size, int zeroed) {
    used = 1;
    return (void __near *)LocalAlloc(zeroed ? ZEROED : 0, size);
}

void *__cdecl _sys_resize(void *block, size_t size, int in_place) { return (void __near *)LocalReAlloc(NEAR(block), size, in_place ? 0 : MAY_MOVE); }
void __cdecl _sys_release(void *block) { LocalFree(NEAR(block)); }
size_t __cdecl _sys_size_of(void *block) { return LocalSize(NEAR(block)); }
int __cdecl _sys_check_heap(void) { return used ? 0 : 1; }
void __cdecl _sys_shrink_heap(void) { LocalCompact(0xffff); }
