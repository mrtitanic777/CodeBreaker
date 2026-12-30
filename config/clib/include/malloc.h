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
#define _HEAPEMPTY (-1)
#define _HEAPOK (-2)
#define _HEAPBADBEGIN (-3)
#define _HEAPBADNODE (-4)

void *_LIB_CALL _alloca(size_t size);   /* (the compiler's own, on the stack) */

#if !__STDC__                           /* the older names */
#define alloca _alloca
#endif

#ifdef __cplusplus
}
#endif

#endif
