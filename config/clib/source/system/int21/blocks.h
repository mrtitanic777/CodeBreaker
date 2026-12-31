/* blocks.h -- the heaps of 16 bits: a near one in the program's data segment, and a far one of many segments.

   A piece of a segment holds blocks, one behind the other; before each stands a word with its size, which is even, and 1 more while
   it is in use. The last one has the size 0. */
#ifndef BLOCKS_H
#define BLOCKS_H

#include "int21.h"

#define MOST_IN_A_BLOCK 0xffd0U

struct piece {
    unsigned next;                      /* the segment of the next one; 0: there is none */
    unsigned end;                       /* where the last block stands */
};
typedef struct piece __far *PIECE;

/* Makes one of a place of that many bytes. */
void __cdecl _heap_begin(PIECE piece, unsigned size);
/* It now ends behind `to`: more is free. */
void __cdecl _heap_extend(PIECE piece, unsigned to);
/* A block of `size` bytes, or null. */
void __far *__cdecl _heap_take(PIECE piece, unsigned size);
void __cdecl _heap_give(void __far *block);
unsigned __cdecl _heap_size(void __far *block);
/* The block gets that size where it is, or not. */
int __cdecl _heap_change(void __far *block, unsigned size);
int __cdecl _heap_is_good(PIECE piece);
/* What is free at the end goes: where the piece ends now. */
unsigned __cdecl _heap_cut(PIECE piece);

/* One block after the other (_heapwalk); what is not in use is filled. */
void __far *__cdecl _heap_next(PIECE piece, void __far *after);
int __cdecl _heap_is_used(void __far *block);
void __cdecl _heap_fill(PIECE piece, char value);

/* ---- each system has these */

/* A segment of its own with that many bytes, 0: no. It gets another size; 0: it has the old one. It is given back. */
unsigned __cdecl _heap_segment(unsigned size);
int __cdecl _heap_resize_segment(unsigned segment, unsigned size);
void __cdecl _heap_release_segment(unsigned segment);
/* A place of more than one segment, perhaps, all 0; the last function gives it back, too. */
unsigned __cdecl _heap_huge(unsigned long size);

/* ---- as the _sys_ functions of memory, for the one heap and the other */

void __near *__cdecl _near_allocate(size_t size, int zeroed);
void __near *__cdecl _near_resize(void __near *block, size_t size, int in_place);
void __cdecl _near_release(void __near *block);
size_t __cdecl _near_size_of(void __near *block);
int __cdecl _near_check_heap(void);
void __cdecl _near_shrink_heap(void);

/* As _heap_next and _heap_fill, for the whole heap. */
void __far *__cdecl _near_next_block(void __far *after);
void __cdecl _near_fill_heap(char value);
extern PIECE _near_heap;                /* (in DOS) null: nothing was taken yet */
unsigned __cdecl _near_room(void);      /* so large may one more block at its end be */

void __far *__cdecl _far_allocate(size_t size, int zeroed);
void __far *__cdecl _far_resize(void __far *block, size_t size, int in_place);
void __cdecl _far_release(void __far *block);
size_t __cdecl _far_size_of(void __far *block);
int __cdecl _far_check_heap(void);
void __cdecl _far_shrink_heap(void);
void __far *__cdecl _far_next_block(void __far *after);
void __cdecl _far_fill_heap(char value);
extern unsigned _far_heap;              /* its first segment, the newest */

#endif
