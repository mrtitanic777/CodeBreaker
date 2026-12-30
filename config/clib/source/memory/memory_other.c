/* _memicmp _memccpy: blocks compared but for small and large letters, and copied up to a byte */
#include <ctype.h>
#include <string.h>

int __cdecl _memicmp(const void *a, const void *b, unsigned int count) {
    const unsigned char *x = a, *y = b;
    for (; count > 0; --count, ++x, ++y) {
        const int difference = tolower(*x) - tolower(*y);
        if (difference != 0) return difference;
    }
    return 0;
}

void *__cdecl _memccpy(void *to, const void *from, int last, unsigned int count) {
    char *t = to;
    const char *f = from;
    while (count-- > 0)
        if ((*t++ = *f++) == (char)last) return t;
    return 0;
}
