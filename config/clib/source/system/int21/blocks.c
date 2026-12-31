/* _heap_begin _heap_extend _heap_take _heap_give _heap_size _heap_change _heap_is_good _heap_cut: blocks in a piece of a segment */
#include "blocks.h"

typedef unsigned __far *BLOCK;
#define IN_USE 1U
#define FIRST(piece) ((BLOCK)((piece) + 1))
#define END(piece) ((BLOCK)FAR_POINTER(SEGMENT_OF(piece), (piece)->end))
#define BLOCK_OF(pointer) ((BLOCK)(pointer) - 1)

void __cdecl _heap_begin(PIECE piece, unsigned size) {
    const unsigned at = OFFSET_OF(FIRST(piece));
    piece->next = 0;
    piece->end = OFFSET_OF(piece) + size - 2;
    *FIRST(piece) = piece->end - at - 2;
    *END(piece) = IN_USE;
}

void __cdecl _heap_extend(PIECE piece, unsigned to) {
    const BLOCK old = END(piece);
    *old = to - 2 - piece->end - 2;     /* (the last one becomes a block) */
    piece->end = to - 2;
    *END(piece) = IN_USE;
}

static BLOCK next(BLOCK block) { return (BLOCK)((char __far *)block + (*block & ~IN_USE) + 2); }

/* What is free behind a block becomes part of it. */
static void join(BLOCK block) {
    BLOCK other;
    while (other = next(block), !(*other & IN_USE)) *block += *other + 2;
}

/* The block has `size` bytes and is in use; the rest is one of its own. */
static void take(BLOCK block, unsigned size) {
    const unsigned has = *block & ~IN_USE;
    *block = has | IN_USE;
    if (has - size < 4) return;
    *block = size;
    *next(block) = has - size - 2;
    *block = size | IN_USE;
}

void __far *__cdecl _heap_take(PIECE piece, unsigned size) {
    const BLOCK end = END(piece);
    BLOCK block;
    size = (size + 1) & ~1U;
    for (block = FIRST(piece); block != end; block = next(block)) {
        if (*block & IN_USE) continue;
        join(block);
        if (*block < size) continue;
        take(block, size);
        return block + 1;
    }
    return 0;
}

unsigned __cdecl _heap_size(void __far *block) { return *BLOCK_OF(block) & ~IN_USE; }
void __cdecl _heap_give(void __far *block) { *BLOCK_OF(block) &= ~IN_USE; }

int __cdecl _heap_change(void __far *pointer, unsigned size) {
    const BLOCK block = BLOCK_OF(pointer);
    size = (size + 1) & ~1U;
    join(block);
    if ((*block & ~IN_USE) < size) return 0;
    take(block, size);
    return 1;
}

int __cdecl _heap_is_good(PIECE piece) {
    BLOCK block = FIRST(piece);
    while (OFFSET_OF(block) != piece->end) {
        const BLOCK behind = next(block);
        if (OFFSET_OF(behind) <= OFFSET_OF(block) || OFFSET_OF(behind) > piece->end) return 0;
        block = behind;
    }
    return *block == IN_USE;
}

unsigned __cdecl _heap_cut(PIECE piece) {
    const BLOCK end = END(piece);
    BLOCK block;
    unsigned at;
    for (block = FIRST(piece); block != end; block = next(block)) {
        if (*block & IN_USE) continue;
        join(block);
        if (next(block) != end) continue;
        at = (OFFSET_OF(block) + 4 + 15) & ~15U;            /* (segments grow and shrink by 16) */
        if (at > piece->end) break;
        piece->end = at - 2;
        *block = piece->end - OFFSET_OF(block) - 2;
        *END(piece) = IN_USE;
        break;
    }
    return piece->end + 2;
}
