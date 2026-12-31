/* wcsxfrm: a text made such that wcscmp has the order of the locale */
#include <wchar.h>

/* (in the locale "C" it is the text itself) */
size_t __cdecl wcsxfrm(wchar_t *to, const wchar_t *from, size_t count) {
    size_t n = 0;
    for (; from[n] != 0; ++n)
        if (n < count) to[n] = from[n];
    if (n < count) to[n] = 0;
    return n;
}
