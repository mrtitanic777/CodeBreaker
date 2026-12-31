/* _lfind _lsearch: a member looked for in an array of any order */
#include <search.h>
#include <string.h>

void *__cdecl _lfind(const void *key, const void *array, unsigned int *count, unsigned int size, int (__cdecl *compare)(const void *, const void *)) {
    const char *member = array;
    unsigned left;
    for (left = *count; left != 0; --left) {
        if ((*compare)(key, member) == 0) return (void *)member;
        member += size;
    }
    return 0;
}

/* A new one goes behind the last. */
void *__cdecl _lsearch(const void *key, void *array, unsigned int *count, unsigned int size, int (__cdecl *compare)(const void *, const void *)) {
    void *const found = _lfind(key, array, count, size, compare);
    return found != 0 ? found : memcpy((char *)array + (size_t)(*count)++ * size, key, size);
}
