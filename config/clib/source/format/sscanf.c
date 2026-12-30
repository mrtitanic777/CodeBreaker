/* sscanf: values from a text */
#include <stdio.h>
#include "format.h"

int __cdecl sscanf(const char *from, const char *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _lib_scan_text(from, format, more);
    va_end(more);
    return count;
}
