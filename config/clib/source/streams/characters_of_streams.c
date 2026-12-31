/* _fgetchar _fputchar _getw _putw _fileno: a character or a number at a time, and a stream's number */
#include "streams.h"

int __cdecl _fgetchar(void) { return getchar(); }
int __cdecl _fputchar(int c) { return putchar(c); }
int __cdecl _fileno(FILE *stream) { return stream->_file; }

/* (EOF may also be the number: ask feof) */
int __cdecl _getw(FILE *stream) {
    int number, i;
    _lib_hold(stream);
    for (i = 0; i < (int)sizeof(number); ++i) ((char *)&number)[i] = (char)_lib_get(stream);
    if (stream->_flag & (_IOEOF | _IOERR)) number = EOF;
    _lib_let_go(stream);
    return number;
}

int __cdecl _putw(int number, FILE *stream) {
    ADDRESSED int kept;
    size_t written;
    kept = number;
    _lib_hold(stream);
    written = _lib_write((const char *)&kept, sizeof(kept), stream);
    _lib_let_go(stream);
    return written == sizeof(number) ? number : EOF;
}
