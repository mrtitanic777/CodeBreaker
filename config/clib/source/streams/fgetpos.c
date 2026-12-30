/* fgetpos: where a stream is, for fsetpos */
#include <stdio.h>
#include "streams.h"

int __cdecl fgetpos(FILE *stream, fpos_t *place) {
    _lib_hold(stream);
    *place = _lib_tell(stream);
    _lib_let_go(stream);
    return *place == -1 ? -1 : 0;
}
