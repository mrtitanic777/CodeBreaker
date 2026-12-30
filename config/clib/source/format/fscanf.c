/* fscanf: values from a stream */
#include <stdio.h>
#include "format.h"

int __cdecl fscanf(FILE *stream, const char *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _lib_scan(stream, format, more);
    va_end(more);
    return count;
}
