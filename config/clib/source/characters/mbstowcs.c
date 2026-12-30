/* mbstowcs: a text made one of wide characters */
#include <stddef.h>
#include <stdlib.h>

size_t __cdecl mbstowcs(wchar_t *to, const char *text, size_t count) {
    size_t n = 0;
    for (; (to == 0 || n < count) && text[n] != 0; ++n)
        if (to != 0) to[n] = (unsigned char)text[n];
    if (to != 0 && n < count) to[n] = 0;
    return n;
}
