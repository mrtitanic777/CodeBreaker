/* fgetc: the next character */
#include <stdio.h>
#include "streams.h"

int __cdecl fgetc(FILE *stream) {
    int result;
    _lib_hold(stream);
    result = _lib_get(stream);
    _lib_let_go(stream);
    return result;
}
