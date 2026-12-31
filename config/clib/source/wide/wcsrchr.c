/* wcsrchr: the last place of a character in a text */
#include <wchar.h>

wchar_t *__cdecl wcsrchr(const wchar_t *in, wchar_t c) {
    const wchar_t *last = 0;
    for (;; ++in) {
        if (*in == c) last = in;
        if (*in == 0) return (wchar_t *)last;
    }
}
