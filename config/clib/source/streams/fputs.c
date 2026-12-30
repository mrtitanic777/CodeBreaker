/* fputs: a text written */
#include <stdio.h>
#include "streams.h"

int __cdecl fputs(const char *text, FILE *stream) {
    size_t length = 0, written;
    while (text[length] != 0) ++length;
    _lib_hold(stream);
    written = _lib_write(text, length, stream);
    _lib_let_go(stream);
    return written == length ? 0 : EOF;
}
