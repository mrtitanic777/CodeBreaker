/* _near_next_block _near_fill_heap _memmax _memavl _freect: the near heap is Windows' own: it does not show its blocks */
#include <malloc.h>
#include "../int21/blocks.h"

unsigned __far __pascal LocalCompact(unsigned size);

void __far *__cdecl _near_next_block(void __far *after) {
    (void)after;
    return 0;
}
void __cdecl _near_fill_heap(char value) { (void)value; }

size_t __cdecl _memmax(void) { return LocalCompact(0); }
size_t __cdecl _memavl(void) { return LocalCompact(0); }
unsigned int __cdecl _freect(size_t size) { return size > 0xfff8 ? 0 : LocalCompact(0) / (size + 4); }
