/* lfind: the older name of _lfind */
#include <search.h>

void *__cdecl lfind(const void *key, const void *array, unsigned int *count, unsigned int size, int (__cdecl *compare)(const void *, const void *)) { return _lfind(key, array, count, size, compare); }
