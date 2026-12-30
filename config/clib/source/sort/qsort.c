/* qsort: an array sorted */
#include <stdlib.h>

typedef int (__cdecl *order)(const void *, const void *);

static void exchange(char *a, char *b, size_t size) {
    for (; size > 0; --size, ++a, ++b) {
        const char c = *a;
        *a = *b;
        *b = c;
    }
}

/* The array as a tree, where the members 2i + 1 and 2i + 2 hang on member i: lets member `i` sink until none below it is larger. */
static void sink(char *array, size_t i, size_t count, size_t size, order compare) {
    while (i < count / 2) {
        size_t larger = 2 * i + 1;
        if (larger + 1 < count && (*compare)(array + larger * size, array + (larger + 1) * size) < 0) ++larger;
        if ((*compare)(array + i * size, array + larger * size) >= 0) return;
        exchange(array + i * size, array + larger * size, size);
        i = larger;
    }
}

/* (a heap sort: no array makes it slow, and it needs no stack) */
void __cdecl qsort(void *array, size_t count, size_t size, order compare) {
    char *members = array;
    size_t i;
    for (i = count / 2; i-- > 0;) sink(members, i, count, size, compare);
    for (; count > 1; --count) {
        exchange(members, members + (count - 1) * size, size);
        sink(members, 0, count - 1, size, compare);
    }
}
