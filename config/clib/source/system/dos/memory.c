/* _sys_allocate _sys_resize _sys_release _sys_size_of _sys_check_heap _sys_shrink_heap: the heap */
#include <stdlib.h>
#include <string.h>
#include "../int21/int21.h"
#include "dos.h"

/* The near heap: from the end of the stack up to 64 KB of DGROUP. Block stands behind block; before each stands a word with its
   size, which is even, and 1 more when it is in use. The last one has the size 0. */
typedef unsigned __near *BLOCK;
#define IN_USE 1U
#define STEP 0x2000U                    /* so much more is taken from DOS at a time */

static BLOCK first, end;

/* The program has its memory up to `to` in DGROUP, or not. */
static int reach(unsigned to) {
    struct registers r = {0};
    r.ax = 0x4a00;
    r.es = _psp;
    r.bx = SEGMENT_OF(&first) - _psp + (to >> 4);
    return _int21(&r) == 0;
}

/* `size` bytes more at the end, better a whole step. */
static int grow(unsigned size) {
    const unsigned at = first == 0 ? (_dos_stack_top + 15) & ~15U : (unsigned)end + 2;
    const unsigned room = 0xfff0U - at;
    unsigned more;
    if (at > 0xfff0U || size > room - 4) return 0;
    more = (size + 4 + 15) & ~15U;
    if (more > room) return 0;
    if (more < STEP && STEP <= room && reach(at + STEP)) more = STEP;
    else if (!reach(at + more)) return 0;
    if (first == 0) {
        first = (BLOCK)at;
        *first = more - 4;
    } else {
        *end = more - 2;                /* (the old end becomes a block) */
    }
    end = (BLOCK)(at + more - 2);
    *end = IN_USE;
    return 1;
}

static BLOCK next(BLOCK block) { return (BLOCK)((char __near *)block + (*block & ~IN_USE) + 2); }

/* What is free behind a block becomes part of it. */
static void join(BLOCK block) {
    BLOCK other;
    while (other = next(block), !(*other & IN_USE)) *block += *other + 2;
}

/* The block has `size` bytes and is in use; the rest is one of its own. */
static void take(BLOCK block, unsigned size) {
    const unsigned has = *block & ~IN_USE;
    if (has - size >= 4) {
        *block = size;
        *next(block) = has - size - 2;
        *block = size | IN_USE;
    } else {
        *block = has | IN_USE;
    }
}

void *__cdecl _sys_allocate(size_t size, int zeroed) {
    BLOCK block;
    if (size > 0xffe0U) return 0;
    size = (size + 1) & ~1U;
    do {
        for (block = first; block != 0 && block != end; block = next(block)) {
            if (*block & IN_USE) continue;
            join(block);
            if (*block < size) continue;
            take(block, size);
            if (zeroed) memset(block + 1, 0, size);
            return block + 1;
        }
    } while (grow(size));
    return 0;
}

#define BLOCK_OF(pointer) ((BLOCK)(pointer) - 1)

size_t __cdecl _sys_size_of(void *pointer) { return *BLOCK_OF(pointer) & ~IN_USE; }
void __cdecl _sys_release(void *pointer) { *BLOCK_OF(pointer) &= ~IN_USE; }

void *__cdecl _sys_resize(void *pointer, size_t size, int in_place) {
    const BLOCK block = BLOCK_OF(pointer);
    void *other;
    if (size > 0xffe0U) return 0;
    size = (size + 1) & ~1U;
    join(block);
    if ((*block & ~IN_USE) >= size) {
        take(block, size);
        return pointer;
    }
    if (in_place) return 0;
    other = _sys_allocate(size, 0);
    if (other == 0) return 0;
    memcpy(other, pointer, *block & ~IN_USE);
    _sys_release(pointer);
    return other;
}

int __cdecl _sys_check_heap(void) {
    BLOCK block = first;
    if (block == 0) return 1;
    while (block != end) {
        const BLOCK behind = next(block);
        if (behind <= block || behind > end) return 2;
        block = behind;
    }
    return *end == IN_USE ? 0 : 2;
}

void __cdecl _sys_shrink_heap(void) {
    BLOCK block;
    unsigned at;
    for (block = first; block != 0 && block != end; block = next(block)) {
        if (*block & IN_USE) continue;
        join(block);
        if (next(block) != end) continue;
        at = ((unsigned)block + 4 + 15) & ~15U;
        if (at > (unsigned)end || !reach(at)) return;
        end = (BLOCK)(at - 2);
        *block = at - 2 - (unsigned)block - 2;
        *end = IN_USE;
        return;
    }
}
