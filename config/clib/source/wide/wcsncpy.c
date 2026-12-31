/* wcsncpy: a text copied, but no more than so much */
#include <wchar.h>

/* The rest is filled with 0; a longer text has none at its end. */
wchar_t *__cdecl wcsncpy(wchar_t *to, const wchar_t *from, size_t count) {
    wchar_t *t = to;
    for (; count > 0 && *from != 0; --count) *t++ = *from++;
    for (; count > 0; --count) *t++ = 0;
    return to;
}
