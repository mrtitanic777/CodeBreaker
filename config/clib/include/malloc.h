/* malloc.h -- the heap. */
#ifndef _INC_MALLOC
#define _INC_MALLOC

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void *_LIB_CALL malloc(size_t size);
void *_LIB_CALL calloc(size_t count, size_t size);
void *_LIB_CALL realloc(void *block, size_t size);
void _LIB_CALL free(void *block);

void *_LIB_CALL _expand(void *block, size_t size);
size_t _LIB_CALL _msize(void *block);
int _LIB_CALL _heapmin(void);
int _LIB_CALL _heapchk(void);

/* One block after the other: `_pentry` null for the first. _HEAPOK: there was one more, _HEAPEND: there was none. _heapset fills what is not in use. */
typedef struct _heapinfo {
    int _LIB_FAR *_pentry;
    size_t _size;
    int _useflag;
} _HEAPINFO;
#define _FREEENTRY 0
#define _USEDENTRY 1
int _LIB_CALL _heapwalk(_HEAPINFO *at);
int _LIB_CALL _heapset(unsigned int value);
#ifndef _LIB_16
size_t _LIB_CALL _heapused(size_t *used, size_t *committed);    /* the bytes of its blocks and those it has memory for (either may be null); gives those it has addresses for */
#endif
int _LIB_CALL _heapadd(void _LIB_FAR *memory, size_t size);     /* (always -1: the heap takes its memory from the system alone) */
extern unsigned int _LIB_NEAR _amblksiz;        /* so much of it at a time */
#define _HEAPEMPTY (-1)
#define _HEAPOK (-2)
#define _HEAPBADBEGIN (-3)
#define _HEAPBADNODE (-4)
#define _HEAPEND (-5)                   /* from _heapwalk: that was the last block */

void *_LIB_CALL _alloca(size_t size);   /* (the compiler's own, on the stack) */

#ifdef _LIB_16
/* Every memory model has both heaps: the far one, and the near one in the program's data segment. */
void __far *__cdecl _fmalloc(size_t size);
void __far *__cdecl _fcalloc(size_t count, size_t size);
void __far *__cdecl _frealloc(void __far *block, size_t size);
void __far *__cdecl _fexpand(void __far *block, size_t size);
void __cdecl _ffree(void __far *block);
size_t __cdecl _fmsize(void __far *block);
int __cdecl _fheapmin(void);
int __cdecl _fheapchk(void);
void __near *__cdecl _nmalloc(size_t size);
void __near *__cdecl _ncalloc(size_t count, size_t size);
void __near *__cdecl _nrealloc(void __near *block, size_t size);
void __near *__cdecl _nexpand(void __near *block, size_t size);
void __cdecl _nfree(void __near *block);
size_t __cdecl _nmsize(void __near *block);
int __cdecl _nheapmin(void);
int __cdecl _nheapchk(void);
int __cdecl _fheapwalk(_HEAPINFO *at);
int __cdecl _fheapset(unsigned int value);
int __cdecl _nheapwalk(_HEAPINFO *at);
int __cdecl _nheapset(unsigned int value);
size_t __cdecl _memmax(void);           /* the largest block that _nmalloc can give now */
size_t __cdecl _memavl(void);           /* and all that is left there */
unsigned int __cdecl _freect(size_t size);      /* so many blocks of this size */
size_t __cdecl _stackavail(void);       /* so much of the stack is free */

/* A block that may be larger than a segment, all 0. Beyond 128 KB the size has to be a power of 2. */
void __huge *__cdecl _halloc(long count, size_t size);
void __cdecl _hfree(void __huge *block);
#endif

#if !__STDC__                           /* the older names */
#define alloca _alloca
#ifdef _LIB_16
void __huge *__cdecl halloc(long count, size_t size);
void __cdecl hfree(void __huge *block);
size_t __cdecl stackavail(void);
#endif
#endif

#ifdef __cplusplus
}
#endif

#endif
