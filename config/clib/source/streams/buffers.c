/* _filbuf _flsbuf _lib_at_end_of_streams _lib_get _lib_put _lib_write _lib_unget _lib_flush _lib_drop_buffer: a stream's buffer filled and emptied */
#include <io.h>
#include <string.h>
#include "../files/open_files.h"
#include "streams.h"

/* (so that what is written goes out at the end: see all_streams.c) */
int (__cdecl *_lib_at_end_of_streams)(void) = _lib_flush_written;

/* Before the first character. Output that a person sees has none. */
static void make_buffer(FILE *stream) {
    if (stream->_base != 0 || (stream->_flag & _IONBF)) return;
    if (!((stream == stdout || stream == stderr) && _isatty(stream->_file))) {
        stream->_base = _sys_allocate(BUFFER_SIZE, 0);
        if (stream->_base != 0) {
            stream->_flag |= OWN_BUFFER;
            _lib_beside(stream)->size = BUFFER_SIZE;
            stream->_ptr = stream->_base;
            return;
        }
    }
    stream->_flag |= _IONBF;
}

/* A stream without a buffer has one character. */
static void one_character(FILE *stream) {
    struct beside *beside = _lib_beside(stream);
    stream->_ptr = stream->_base = &beside->one;
    beside->size = 1;
}

int __cdecl _filbuf(FILE *stream) {
    int have;
    stream->_cnt = 0;
    if (!(stream->_flag & IN_USE) || (stream->_flag & _IOSTRG)) return EOF;
    if (stream->_flag & _IOWRT) {
        stream->_flag |= _IOERR;
        return EOF;
    }
    stream->_flag |= _IOREAD;
    make_buffer(stream);
    if (stream->_flag & _IONBF) one_character(stream);
    stream->_ptr = stream->_base;
    have = _read(stream->_file, stream->_base, _lib_beside(stream)->size);
    if (have <= 0) {
        stream->_flag |= have == 0 ? _IOEOF : _IOERR;
        return EOF;
    }
    stream->_cnt = have - 1;
    return (unsigned char)*stream->_ptr++;
}

/* The stream becomes one that is written. 0: it cannot. */
static int may_write(FILE *stream) {
    if (stream->_flag & _IOWRT) return 1;
    if (!(stream->_flag & _IORW) || ((stream->_flag & _IOREAD) && !(stream->_flag & _IOEOF))) {
        stream->_flag |= _IOERR;
        stream->_cnt = 0;
        return 0;
    }
    stream->_flag = (stream->_flag & ~(_IOREAD | _IOEOF)) | _IOWRT;
    stream->_ptr = stream->_base;
    stream->_cnt = 0;
    return 1;
}

/* What is in the buffer goes to the file, which leaves the buffer empty. */
static int empty(FILE *stream) {
    const int have = stream->_ptr - stream->_base;
    stream->_ptr = stream->_base;
    stream->_cnt = 0;
    if (have <= 0 || _write(stream->_file, stream->_base, have) == have) return 1;
    stream->_flag |= _IOERR;
    return 0;
}

int __cdecl _flsbuf(int c, FILE *stream) {
    ADDRESSED char one;
    one = (char)c;
    if (!(stream->_flag & IN_USE) || (stream->_flag & _IOSTRG)) return EOF;
    return _lib_write(&one, 1, stream) == 1 ? c & 0xff : EOF;
}

size_t __cdecl _lib_write(const char *from, size_t count, FILE *stream) {
    size_t left = count, size;
    if (count == 0 || !may_write(stream)) return 0;
    make_buffer(stream);
    if (stream->_flag & _IONBF) {
        /* (_write takes an unsigned int, and gives an int) */
        while (left > 0) {
            const unsigned piece = left > 0x4000 ? 0x4000 : (unsigned)left;
            if (_write(stream->_file, from, piece) != (int)piece) {
                stream->_flag |= _IOERR;
                break;
            }
            from += piece;
            left -= piece;
        }
        stream->_cnt = 0;
        return count - left;
    }
    size = _lib_beside(stream)->size;
    while (left > 0) {
        if (stream->_cnt <= 0) {
            if (!empty(stream)) break;
            stream->_cnt = (int)size;
        }
        if (left >= size && stream->_ptr == stream->_base) {
            const unsigned piece = left > 0x4000 && size <= 0x4000 ? 0x4000 : (unsigned)size;
            stream->_cnt = 0;
            if (_write(stream->_file, from, piece) != (int)piece) {
                stream->_flag |= _IOERR;
                break;
            }
            from += piece;
            left -= piece;
        } else {
            const size_t piece = left < (size_t)stream->_cnt ? left : (size_t)stream->_cnt;
            memcpy(stream->_ptr, from, piece);
            stream->_ptr += piece;
            stream->_cnt -= (int)piece;
            from += piece;
            left -= piece;
        }
    }
    return count - left;
}

int __cdecl _lib_get(FILE *stream) { return --stream->_cnt >= 0 ? (unsigned char)*stream->_ptr++ : _filbuf(stream); }

int __cdecl _lib_put(int c, FILE *stream) {
    if (--stream->_cnt >= 0) return (unsigned char)(*stream->_ptr++ = (char)c);
    return _flsbuf(c, stream);
}

int __cdecl _lib_unget(int c, FILE *stream) {
    if (c == EOF || !((stream->_flag & _IOREAD) || ((stream->_flag & _IORW) && !(stream->_flag & _IOWRT)))) return EOF;
    if (stream->_cnt < 0) stream->_cnt = 0;
    if (stream->_base == 0) {
        make_buffer(stream);
        if (stream->_flag & _IONBF) one_character(stream);
    }
    if (stream->_ptr == stream->_base) {
        if (stream->_cnt != 0) return EOF;          /* (there is no room) */
        ++stream->_ptr;
        _lib_took(stream->_file);
    }
    if (stream->_flag & _IOSTRG) --stream->_ptr;    /* (a text of the program, which may be constant) */
    else *--stream->_ptr = (char)c;
    ++stream->_cnt;
    stream->_flag = (stream->_flag & ~_IOEOF) | _IOREAD;
    return c & 0xff;
}

/* What was read ahead is forgotten. */
int __cdecl _lib_flush(FILE *stream) {
    int good = 1;
    if ((stream->_flag & (_IOREAD | _IOWRT)) == _IOWRT && stream->_base != 0 && !(stream->_flag & _IONBF)) {
        good = empty(stream);
        if (good && (stream->_flag & _IORW)) stream->_flag &= ~_IOWRT;
    }
    stream->_ptr = stream->_base;
    stream->_cnt = 0;
    if (good && _lib_beside(stream)->commits) good = _commit(stream->_file) == 0;
    return good ? 0 : EOF;
}

void __cdecl _lib_drop_buffer(FILE *stream) {
    if (stream->_flag & OWN_BUFFER) _sys_release(stream->_base);
    stream->_flag &= ~(OWN_BUFFER | _IONBF);
    stream->_ptr = stream->_base = 0;
    stream->_cnt = 0;
}
