/* strcmp strncmp strcoll strxfrm: texts compared */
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

int __cdecl strncmp(const char *a, const char *b, size_t count) {
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    for (; count > 0; --count, ++x, ++y) {
        if (*x != *y) return (int)*x - (int)*y;
        if (*x == 0) break;
    }
    return 0;
}

/* (the order of the locale "C" is that of the characters' numbers) */
int __cdecl strcoll(const char *a, const char *b) { return strcmp(a, b); }

size_t __cdecl strxfrm(char *to, const char *from, size_t count) {
    if (count != 0) strncpy(to, from, count);
    return strlen(from);
}
