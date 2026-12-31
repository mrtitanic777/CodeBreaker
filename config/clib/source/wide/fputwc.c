/* fputwc: a character written */
#include "wide_streams.h"

wint_t __cdecl fputwc(wint_t c, FILE *stream) {
    size_t written;
    _lib_hold(stream);
    written = _lib_write_wide(&c, 1, stream);
    _lib_let_go(stream);
    return written == 1 ? c : WEOF;
}
