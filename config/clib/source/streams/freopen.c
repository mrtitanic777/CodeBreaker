/* freopen: a stream that leads to another file */
#include <share.h>
#include <stdio.h>
#include "streams.h"

FILE *__cdecl freopen(const char *path, const char *mode, FILE *stream) {
    FILE *opened;
    _lib_hold(stream);
    if (stream->_flag & IN_USE) _lib_close(stream);
    opened = _lib_open(path, mode, _SH_DENYNO, stream);
    _lib_let_go(stream);
    return opened;
}
