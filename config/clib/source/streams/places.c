/* _lib_tell _lib_seek _lib_took _lib_bytes_of: where a stream is in its file */
#include <errno.h>
#include <io.h>
#include "../files/open_files.h"
#include "streams.h"

void __cdecl _lib_took(int number) {
    if (number >= 0 && number < MOST_FILES) _lib_files[number].taken = 1;
}

long __cdecl _lib_bytes_of(struct open_file *f, long place, long count) {
    ADDRESSED char piece[128];
    ADDRESSED size_t have;
    ADDRESSED long there;
    size_t at = 0;
    long bytes = 0;
    int after_cr = 0;
    have = 0;
    if (_sys_seek(f->handle, place, 0, &there) != 0) return 0;
    for (;; ++at) {
        if (at == have) {
            at = 0;
            if (_sys_read(f->handle, piece, sizeof(piece), &have) != 0 || have == 0) return bytes;
        }
        /* (CR and LF are one character: the one that began with the CR) */
        if (after_cr && piece[at] == '\n') {
            after_cr = 0;
            ++bytes;
            continue;
        }
        if (count-- == 0) return bytes;
        after_cr = piece[at] == '\r';
        ++bytes;
    }
}

long __cdecl _lib_tell(FILE *stream) {
    struct open_file *f = _lib_file(stream->_file);
    ADDRESSED long place, there;
    int before, have;
    if (f == 0) return -1;
    if (stream->_cnt < 0) stream->_cnt = 0;
    place = _lseek(stream->_file, 0, 1);
    if (place < 0 || (stream->_base == 0 && !(stream->_flag & _IONBF))) return place;
    before = stream->_ptr - stream->_base;
    if (stream->_flag & _IOWRT) {
        if (stream->_flag & _IONBF) return place;
        if (before != 0 && (f->flags & APPENDS)) _sys_seek(f->handle, 0, 2, &place);     /* (that is where it will be written) */
        if (f->flags & IS_TEXT) {
            const char *c;
            for (c = stream->_base; c < stream->_ptr; ++c) place += *c == '\n';
        }
        return place + before;
    }
    if (!(stream->_flag & _IOREAD)) return place;
    have = before + stream->_cnt;
    if (have == 0) return place;                        /* (nothing was read since the last fseek, or the end was met) */
    if (!(f->flags & IS_TEXT) || (unsigned)have == f->taken) return place - stream->_cnt;
    there = place - f->taken;
    there += _lib_bytes_of(f, there, before);
    _sys_seek(f->handle, place, 0, &place);
    return there;
}

int __cdecl _lib_seek(FILE *stream, long distance, int from) {
    if (!(stream->_flag & IN_USE) || from < 0 || from > 2) {
        errno = EINVAL;
        return -1;
    }
    stream->_flag &= ~_IOEOF;
    if (from == SEEK_CUR) {
        distance += _lib_tell(stream);
        from = SEEK_SET;
    }
    _lib_flush(stream);
    if (stream->_flag & _IORW) stream->_flag &= ~(_IOREAD | _IOWRT);
    return _lseek(stream->_file, distance, from) == -1 ? -1 : 0;
}
