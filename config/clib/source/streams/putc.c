/* putc: a character written */
#include <stdio.h>
#include "streams.h"

int __cdecl putc(int c, FILE *stream) {
    int result;
    _lib_hold(stream);
    result = _lib_put(c, stream);
    _lib_let_go(stream);
    return result;
}
