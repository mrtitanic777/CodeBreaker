/* puts: a line to the output */
#include <stdio.h>
#include "streams.h"

int __cdecl puts(const char *text) {
    size_t length = 0, written;
    while (text[length] != 0) ++length;
    _lib_hold(stdout);
    written = _lib_write(text, length, stdout) + _lib_write("\n", 1, stdout);
    _lib_let_go(stdout);
    return written == length + 1 ? 0 : EOF;
}
