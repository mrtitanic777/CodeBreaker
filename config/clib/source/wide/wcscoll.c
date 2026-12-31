/* wcscoll: two texts compared in the order of the locale */
#include <wchar.h>

/* (that of the locale "C" is the order of the characters' numbers) */
int __cdecl wcscoll(const wchar_t *a, const wchar_t *b) {
    for (; *a == *b; ++a, ++b)
        if (*a == 0) return 0;
    return *a < *b ? -1 : 1;
}
