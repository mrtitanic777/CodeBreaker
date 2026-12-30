/* memcmp: two blocks compared */
#include <string.h>

#ifdef _MSC_VER
#pragma function(memcmp)
#endif

int __cdecl memcmp(const void *a, const void *b, size_t count) {
    const unsigned char *x = a, *y = b;
    for (; count > 0; --count, ++x, ++y)
        if (*x != *y) return *x < *y ? -1 : 1;
    return 0;
}
