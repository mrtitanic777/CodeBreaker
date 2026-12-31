/* search.h -- a member looked for in an array. */
#ifndef _INC_SEARCH
#define _INC_SEARCH

#include <_library.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* An array in order; `compare` gives less than 0, 0 or more, as strcmp does. */
void *_LIB_CALL bsearch(const void *key, const void *array, size_t count, size_t size, int (_LIB_CALL *compare)(const void *, const void *));
void _LIB_CALL qsort(void *array, size_t count, size_t size, int (_LIB_CALL *compare)(const void *, const void *));

/* One in any order; `compare` gives 0 for the one looked for. _lsearch puts it behind the last if it is not there. */
void *_LIB_CALL _lfind(const void *key, const void *array, unsigned int *count, unsigned int size, int (_LIB_CALL *compare)(const void *, const void *));
void *_LIB_CALL _lsearch(const void *key, void *array, unsigned int *count, unsigned int size, int (_LIB_CALL *compare)(const void *, const void *));

#if !__STDC__                           /* the older names */
void *_LIB_CALL lfind(const void *key, const void *array, unsigned int *count, unsigned int size, int (_LIB_CALL *compare)(const void *, const void *));
void *_LIB_CALL lsearch(const void *key, void *array, unsigned int *count, unsigned int size, int (_LIB_CALL *compare)(const void *, const void *));
#endif

#ifdef __cplusplus
}
#endif

#endif
