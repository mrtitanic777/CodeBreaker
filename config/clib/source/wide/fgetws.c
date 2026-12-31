/* fgetws: a line, its end with it */
#include "wide_streams.h"

wchar_t *__cdecl fgetws(wchar_t *to, int size, FILE *stream) {
    wchar_t *at = to;
    int c = 0;
    if (size <= 0) return 0;
    _lib_hold(stream);
    while (--size > 0 && c != '\n') {
        c = _lib_get_wide(stream);
        if (c == EOF) break;
        *at++ = (wchar_t)c;
    }
    _lib_let_go(stream);
    if (c == EOF && at == to) return 0;
    *at = 0;
    return to;
}
