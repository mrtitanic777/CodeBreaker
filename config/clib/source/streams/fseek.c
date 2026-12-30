/* fseek: where a stream goes on */
#include <stdio.h>
#include "streams.h"

int __cdecl fseek(FILE *stream, long distance, int from) {
    int result;
    _lib_hold(stream);
    result = _lib_seek(stream, distance, from);
    _lib_let_go(stream);
    return result;
}
