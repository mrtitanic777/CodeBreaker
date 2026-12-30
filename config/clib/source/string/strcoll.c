/* strcoll: two texts compared in the order of the locale */
#include <string.h>

/* (that of the locale "C" is the order of the characters' numbers) */
int __cdecl strcoll(const char *a, const char *b) {
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    for (; *x == *y; ++x, ++y)
        if (*x == 0) return 0;
    return *x < *y ? -1 : 1;
}
