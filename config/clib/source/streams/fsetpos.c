/* fsetpos: a stream back where it was */
#include <stdio.h>
#include "streams.h"

int __cdecl fsetpos(FILE *stream, const fpos_t *place) {
    int result;
    _lib_hold(stream);
    result = _lib_seek(stream, *place, SEEK_SET);
    _lib_let_go(stream);
    return result;
}
