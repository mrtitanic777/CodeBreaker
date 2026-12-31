/* putwchar: a character to the output */
#include "wide_streams.h"

wint_t __cdecl putwchar(wint_t c) {
    size_t written;
    _lib_hold(stdout);
    written = _lib_write_wide(&c, 1, stdout);
    _lib_let_go(stdout);
    return written == 1 ? c : WEOF;
}
