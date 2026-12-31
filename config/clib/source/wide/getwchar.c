/* getwchar: the next character of the input */
#include "wide_streams.h"

wint_t __cdecl getwchar(void) {
    wint_t c;
    _lib_hold(stdin);
    c = (wint_t)_lib_get_wide(stdin);
    _lib_let_go(stdin);
    return c;
}
