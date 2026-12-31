/* _near_allocate _near_resize _near_release _near_size_of _near_check_heap _near_shrink_heap: the near heap, which is Windows' own */
#include "win16.h"
#include "../int21/blocks.h"

/* What is fixed (0) has its address as the number that Windows knows it by. */
unsigned __far __pascal LocalAlloc(unsigned flags, unsigned size);
unsigned __far __pascal LocalReAlloc(unsigned block, unsigned size, unsigned flags);
unsigned __far __pascal LocalFree(unsigned block);
unsigned __far __pascal LocalSize(unsigned block);
unsigned __far __pascal LocalCompact(unsigned size);
#define ZEROED 0x40
#define MAY_MOVE 0x02                   /* (when it is made larger: to another place) */

static int used;

void __near *__cdecl _near_allocate(size_t size, int zeroed) {
    used = 1;
    return (void __near *)LocalAlloc(zeroed ? ZEROED : 0, size);
}

void __near *__cdecl _near_resize(void __near *block, size_t size, int in_place) { return (void __near *)LocalReAlloc((unsigned)block, size, in_place ? 0 : MAY_MOVE); }
void __cdecl _near_release(void __near *block) { LocalFree((unsigned)block); }
size_t __cdecl _near_size_of(void __near *block) { return LocalSize((unsigned)block); }
int __cdecl _near_check_heap(void) { return !used; }
void __cdecl _near_shrink_heap(void) { LocalCompact(0xffff); }
