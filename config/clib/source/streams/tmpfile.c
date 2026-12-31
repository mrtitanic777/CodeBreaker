/* tmpfile: a file that is gone when it is closed */
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include "streams.h"

FILE *__cdecl tmpfile(void) {
    char *path = 0;
    FILE *stream = _lib_free_stream();
    int file = -1, i;
    if (stream == 0) return 0;
    for (i = 0; file < 0 && i < 10; ++i) {
        path = _lib_new_name(0, "t");
        if (path == 0) break;
        file = _open(path, _O_CREAT | _O_EXCL | _O_RDWR | _O_BINARY | _O_SHORT_LIVED, 0600);
        if (file < 0) _lib_free_name(path);
    }
    if (file < 0) {
        stream->_flag = 0;
        _lib_let_go(stream);
        return 0;
    }
    stream->_file = file;
    _lib_beside(stream)->temporary = path;
    _lib_let_go(stream);
    return stream;
}
