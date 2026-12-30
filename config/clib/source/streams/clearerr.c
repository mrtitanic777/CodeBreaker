/* clearerr: end and error forgotten */
#include "../files/open_files.h"
#include <stdio.h>
#include "streams.h"

void __cdecl clearerr(FILE *stream) {
    _lib_hold(stream);
    stream->_flag &= ~(_IOEOF | _IOERR);
    if (stream->_file >= 0 && stream->_file < MOST_FILES) _lib_files[stream->_file].flags &= ~AT_END;
    _lib_let_go(stream);
}
