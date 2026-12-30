/* ungetc: a character put back, to be read again */
#include <stdio.h>
#include "streams.h"

int __cdecl ungetc(int c, FILE *stream) {
    int result;
    _lib_hold(stream);
    result = _lib_unget(c, stream);
    _lib_let_go(stream);
    return result;
}
