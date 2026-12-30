/* fflush: what is in the buffer written */
#include <stdio.h>
#include "streams.h"

int __cdecl fflush(FILE *stream) {
    int result;
    if (stream == 0) return _lib_flush_written();
    _lib_hold(stream);
    result = _lib_flush(stream);
    _lib_let_go(stream);
    return result;
}
