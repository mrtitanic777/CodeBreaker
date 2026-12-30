/* fprintf: a text with values in it, to a stream */
#include <stdio.h>
#include "format.h"

int __cdecl fprintf(FILE *stream, const char *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _lib_format_stream(stream, format, more);
    va_end(more);
    return count;
}
