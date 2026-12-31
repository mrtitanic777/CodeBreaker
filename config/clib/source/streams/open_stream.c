/* _lib_open _lib_mode _lib_begin_stream _lib_close _fsopen _fdopen: streams opened and closed */
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdlib.h>
#include "streams.h"

/* One of r w a; then + for both ways, t or b, c or n: what a flush writes goes to the disk or not, and how the file will be used: S R T D. */
int __cdecl _lib_mode(const char *mode, int *flags) {
    int how, seen = 0;
    switch (*mode) {
    case 'r': how = _O_RDONLY; *flags = _IOREAD; break;
    case 'w': how = _O_WRONLY | _O_CREAT | _O_TRUNC; *flags = _IOWRT; break;
    case 'a': how = _O_WRONLY | _O_CREAT | _O_APPEND; *flags = _IOWRT; break;
    default: return -1;
    }
    while (*++mode != 0) {
        int group, set;
        switch (*mode) {
        case '+': group = 1; set = _O_RDWR; break;
        case 't': group = 2; set = _O_TEXT; break;
        case 'b': group = 2; set = _O_BINARY; break;
        case 'c': group = 4; set = 0; *flags |= COMMITS; break;
        case 'n': group = 4; set = 0; break;
        case 'S': group = 8; set = _O_SEQUENTIAL; break;
        case 'R': group = 8; set = _O_RANDOM; break;
        case 'T': group = 16; set = _O_SHORT_LIVED; break;
        case 'D': group = 32; set = _O_TEMPORARY; break;
        default: return how;                            /* (what follows is not for us) */
        }
        if (seen & group) return how;
        seen |= group;
        if (group == 1) {
            how = (how & ~_O_WRONLY) | _O_RDWR;
            *flags = (*flags & ~(_IOREAD | _IOWRT)) | _IORW;
        } else {
            how |= set;
        }
    }
    return how;
}

FILE *__cdecl _lib_begin_stream(FILE *stream, int file, int flags) {
    struct beside *beside = _lib_beside(stream);
    if (file < 0) {
        stream->_flag = 0;
        return 0;
    }
    stream->_flag = flags & 0xff;
    stream->_file = file;
    beside->temporary = 0;
    beside->commits = (char)((flags & COMMITS) != 0);
    return stream;
}

FILE *__cdecl _lib_open(const char *path, const char *mode, int share, FILE *stream) {
    ADDRESSED int flags;
    int file = -1;
    const int how = _lib_mode(mode, &flags);
    if (how != -1) file = _sopen(path, how, share, 0600);
    return _lib_begin_stream(stream, file, flags);
}

FILE *__cdecl _fsopen(const char *path, const char *mode, int share) {
    FILE *stream = _lib_free_stream(), *opened;
    if (stream == 0) return 0;
    opened = _lib_open(path, mode, share, stream);
    _lib_let_go(stream);
    return opened;
}

/* The number was opened as text or not, whatever the mode says of it. */
FILE *__cdecl _fdopen(int file, const char *mode) {
    ADDRESSED int flags;
    FILE *stream;
    if (_lib_mode(mode, &flags) == -1 || _get_osfhandle(file) == -1) return 0;
    stream = _lib_free_stream();
    if (stream == 0) return 0;
    _lib_begin_stream(stream, file, flags);
    _lib_let_go(stream);
    return stream;
}

int __cdecl _lib_close(FILE *stream) {
    struct beside *beside = _lib_beside(stream);
    int result;
    if (!(stream->_flag & IN_USE)) return EOF;
    result = _lib_flush(stream);
    _lib_drop_buffer(stream);
    if (_close(stream->_file) != 0) result = EOF;
    if (beside->temporary != 0) {
        if (_unlink(beside->temporary) != 0) result = EOF;
        free(beside->temporary);
        beside->temporary = 0;
    }
    stream->_flag = 0;
    stream->_file = -1;
    return result;
}
