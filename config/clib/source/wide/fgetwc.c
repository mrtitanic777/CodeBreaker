/* fgetwc: the next character */
#include "wide_streams.h"

wint_t __cdecl fgetwc(FILE *stream) {
    wint_t c;
    _lib_hold(stream);
    c = (wint_t)_lib_get_wide(stream);
    _lib_let_go(stream);
    return c;
}
