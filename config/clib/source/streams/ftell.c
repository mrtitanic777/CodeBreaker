/* ftell: where a stream is */
#include <stdio.h>
#include "streams.h"

long __cdecl ftell(FILE *stream) {
    long result;
    _lib_hold(stream);
    result = _lib_tell(stream);
    _lib_let_go(stream);
    return result;
}
