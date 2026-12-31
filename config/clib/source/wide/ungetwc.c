/* ungetwc: a character put back, to be read again */
#include "wide_streams.h"

wint_t __cdecl ungetwc(wint_t c, FILE *stream) {
    int result;
    if (c == WEOF) return WEOF;
    _lib_hold(stream);
    result = _lib_unget_wide(c, stream);
    _lib_let_go(stream);
    return (wint_t)result;
}
