/* strcmp: two texts compared */
#include <string.h>

#ifdef _MSC_VER
#pragma function(strcmp)
#endif

int __cdecl strcmp(const char *a, const char *b) {
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    for (; *x == *y; ++x, ++y)
        if (*x == 0) return 0;
    return *x < *y ? -1 : 1;
}
