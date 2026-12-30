/* strxfrm: a text made such that strcmp has the order of the locale */
#include <string.h>

/* (in the locale "C" it is the text itself) */
size_t __cdecl strxfrm(char *to, const char *from, size_t count) {
    size_t n = 0;
    for (; from[n] != 0; ++n)
        if (n < count) to[n] = from[n];
    if (n < count) to[n] = 0;
    return n;
}
