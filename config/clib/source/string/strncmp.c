/* strncmp: the beginnings of two texts compared */
#include <string.h>

int __cdecl strncmp(const char *a, const char *b, size_t count) {
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    for (; count > 0; --count, ++x, ++y) {
        if (*x != *y) return (int)*x - (int)*y;
        if (*x == 0) break;
    }
    return 0;
}
