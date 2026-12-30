/* rewind: a stream from the beginning */
#include <stdio.h>
#include "streams.h"

void __cdecl rewind(FILE *stream) {
    _lib_hold(stream);
    _lib_seek(stream, 0, SEEK_SET);
    stream->_flag &= ~(_IOERR | _IOEOF);
    _lib_let_go(stream);
}
