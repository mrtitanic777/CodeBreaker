/* qsort: an array sorted */
#include <stdlib.h>
#include "../library.h"

/* C leaves open how equal members stand afterwards, but people saw the lists that programs sorted. So the parts are chosen as Microsoft's library
   chose them: the member in the middle divides a part, and few members are sorted by selection. That is slow for some large arrays, those with
   few different members among them: when it has taken too long, what is left is sorted as a heap. */
#define FEW 8

typedef int (__cdecl *order)(const void *, const void *);

static void exchange(char *a, char *b, size_t size) {
    if (a == b) return;
    for (; size > 0; --size, ++a, ++b) {
        const char c = *a;
        *a = *b;
        *b = c;
    }
}

/* The largest goes to the end, the first one of equals; then the same without the last. */
static void select(char *members, size_t count, size_t size, order compare) {
    for (; count > 1; --count) {
        size_t largest = 0, i;
        for (i = 1; i < count; ++i)
            if ((*compare)(members + i * size, members + largest * size) > 0) largest = i;
        exchange(members + largest * size, members + (count - 1) * size, size);
    }
}

/* The members as a tree, where 2i + 1 and 2i + 2 hang on member i: lets member `i` sink until none below it is larger. */
static void sink(char *members, size_t i, size_t count, size_t size, order compare) {
    while (i < count / 2) {
        size_t larger = 2 * i + 1;
        if (larger + 1 < count && (*compare)(members + larger * size, members + (larger + 1) * size) < 0) ++larger;
        if ((*compare)(members + i * size, members + larger * size) >= 0) return;
        exchange(members + i * size, members + larger * size, size);
        i = larger;
    }
}
static void sort_as_heap(char *members, size_t count, size_t size, order compare) {
    size_t i;
    for (i = count / 2; i-- > 0;) sink(members, i, count, size, compare);
    for (; count > 1; --count) {
        exchange(members, members + (count - 1) * size, size);
        sink(members, 0, count - 1, size, compare);
    }
}

/* `work`: so many members may still be looked at. */
static void sort(char *members, size_t count, size_t size, order compare, unsigned long *work) {
    while (count > FEW) {
        size_t up = 0, down = count, behind;
        if (*work < count) {
            sort_as_heap(members, count, size, compare);
            return;
        }
        *work -= count;
        /* the middle one waits in front, until it is known where it belongs */
        exchange(members, members + count / 2 * size, size);
        for (;;) {
            do ++up; while (up < count && (*compare)(members + up * size, members) <= 0);
            do --down; while (down > 0 && (*compare)(members + down * size, members) >= 0);
            if (down < up) break;
            exchange(members + up * size, members + down * size, size);
        }
        exchange(members, members + down * size, size);
        /* the smaller side by a call of its own, so that the calls are few at any time */
        behind = count - up;
        if (down >= behind) {
            sort(members + up * size, behind, size, compare, work);
            count = down;
        } else {
            sort(members, down, size, compare, work);
            members += up * size;
            count = behind;
        }
    }
    select(members, count, size, compare);
}

void __cdecl qsort(void *array, size_t count, size_t size, order compare) {
    /* (an array in no order at all takes less than 40 looks at each member) */
    ADDRESSED unsigned long work;
    work = 8000000UL + 40UL * count;
    if (size != 0) sort(array, count, size, compare, &work);
}
