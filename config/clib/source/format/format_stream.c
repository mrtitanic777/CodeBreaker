/* _lib_format_stream: a text with values in it, to a stream */
#include "format.h"

int __cdecl _lib_format_stream(FILE *stream, const char *format, va_list more) {
    int count;
    _lib_hold(stream);
    count = _lib_format_to(_lib_write, stream, format, more);
    _lib_let_go(stream);
    return count;
}
