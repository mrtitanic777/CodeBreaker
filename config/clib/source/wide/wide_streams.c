/* _lib_get_wide _lib_unget_wide _lib_write_wide: wide characters of streams */
#include <errno.h>
#include <io.h>
#include <string.h>
#include "../files/open_files.h"
#include "wide_streams.h"

static int is_text(FILE *stream) {
    const int number = stream->_file;
    return number < 0 || number >= MOST_FILES || (_lib_files[number].flags & IS_TEXT) != 0;
}

/* One byte is left in the buffer: it goes to the front, and more is read behind it. So the two bytes of a character always stand together,
   and can be put back. */
static void read_behind(FILE *stream) {
    const int size = _lib_beside(stream)->size;
    int have;
    if (stream->_cnt != 1 || size < 2) return;
    *stream->_base = *stream->_ptr;
    stream->_ptr = stream->_base;
    have = _read(stream->_file, stream->_base + 1, size - 1);
    if (have > 0) stream->_cnt += have;
}

int __cdecl _lib_get_wide(FILE *stream) {
    int low, high;
    if (is_text(stream)) return _lib_get(stream);
    read_behind(stream);
    low = _lib_get(stream);
    if (low == EOF) return EOF;
    read_behind(stream);
    high = _lib_get(stream);
    return high == EOF ? EOF : high << 8 | low;             /* (half a character at the end is none) */
}

/* A byte, also in front of a buffer that has room behind what is in it. */
static int put_back(int c, FILE *stream) {
    if (stream->_base != 0 && stream->_ptr == stream->_base && stream->_cnt > 0 && stream->_cnt < _lib_beside(stream)->size) {
        memmove(stream->_base + 1, stream->_base, stream->_cnt);
        ++stream->_ptr;
    }
    return _lib_unget(c, stream);
}

int __cdecl _lib_unget_wide(int c, FILE *stream) {
    if (c == EOF) return EOF;
    if (is_text(stream)) {
        if (c > 255) {
            errno = EILSEQ;
            return EOF;
        }
        return _lib_unget(c, stream);
    }
    if (put_back(c >> 8, stream) == EOF) return EOF;
    if (put_back(c & 0xff, stream) != EOF) return c;
    _lib_get(stream);
    return EOF;
}

size_t __cdecl _lib_write_wide(const wchar_t *from, size_t count, FILE *stream) {
    char piece[128];
    size_t done = 0;
    if (!is_text(stream)) return _lib_write((const char *)from, count * sizeof *from, stream) / sizeof *from;
    while (done < count) {
        size_t n = 0, written;
        while (n < sizeof(piece) && done + n < count && from[done + n] < 256) {
            piece[n] = (char)from[done + n];
            ++n;
        }
        if (n == 0) {
            errno = EILSEQ;
            break;
        }
        written = _lib_write(piece, n, stream);
        done += written;
        if (written != n) break;
    }
    return done;
}
