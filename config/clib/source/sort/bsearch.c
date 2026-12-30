/* bsearch: a member looked for in a sorted array */
#include <stdlib.h>

void *__cdecl bsearch(const void *key, const void *array, size_t count, size_t size, int (__cdecl *compare)(const void *, const void *)) {
    const char *from = array;
    while (count > 0) {
        const size_t half = count / 2;
        const char *middle = from + half * size;
        const int order = (*compare)(key, middle);
        if (order == 0) return (void *)middle;
        if (order > 0) {
            from = middle + size;
            count -= half + 1;
        } else {
            count = half;
        }
    }
    return 0;
}
