/* lsearch: the older name of _lsearch */
#include <search.h>

void *__cdecl lsearch(const void *key, void *array, unsigned int *count, unsigned int size, int (__cdecl *compare)(const void *, const void *)) { return _lsearch(key, array, count, size, compare); }
