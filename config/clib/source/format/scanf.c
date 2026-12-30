/* scanf: values from the input */
#include <stdio.h>
#include "format.h"

int __cdecl scanf(const char *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _lib_scan(stdin, format, more);
    va_end(more);
    return count;
}
