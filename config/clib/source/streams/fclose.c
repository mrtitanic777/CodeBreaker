/* fclose: a stream closed */
#include <stdio.h>
#include "streams.h"

int __cdecl fclose(FILE *stream) {
    int result;
    _lib_hold(stream);
    result = _lib_close(stream);
    _lib_let_go(stream);
    return result;
}
