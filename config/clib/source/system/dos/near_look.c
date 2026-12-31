/* _near_next_block _near_fill_heap _memmax _memavl _freect: the near heap, looked at, and what it may still give */
#include <malloc.h>
#include "../int21/blocks.h"

void __far *__cdecl _near_next_block(void __far *after) { return _near_heap == 0 ? (void __far *)0 : _heap_next(_near_heap, after); }

void __cdecl _near_fill_heap(char value) {
    if (_near_heap != 0) _heap_fill(_near_heap, value);
}

/* The largest block that _nmalloc gives now, and all that is free. */
static unsigned most, all;
static void look(void) {
    void __far *block = 0;
    unsigned free = 0;                  /* (blocks beside each other become one when one is taken) */
    most = all = _near_room();
    while ((block = _near_next_block(block)) != 0) {
        if (_heap_is_used(block)) {
            free = 0;
            continue;
        }
        free += _heap_size(block) + (free != 0 ? 2 : 0);
        all += _heap_size(block);
        if (free > most) most = free;
    }
}

size_t __cdecl _memmax(void) {
    look();
    return most & ~1U;
}
size_t __cdecl _memavl(void) {
    look();
    return all;
}

unsigned int __cdecl _freect(size_t size) {
    void __far *block = 0;
    unsigned count;
    size = (size + 1) & ~1U;
    if (size > 0xfffc) return 0;
    count = (_near_room() + 2) / (size + 2);
    while ((block = _near_next_block(block)) != 0)
        if (!_heap_is_used(block)) count += (_heap_size(block) + 2) / (size + 2);
    return count;
}
