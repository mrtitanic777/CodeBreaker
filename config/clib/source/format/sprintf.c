/* sprintf: a text with values in it, to memory */
#include <stdio.h>
#include "format.h"

int __cdecl sprintf(char *to, const char *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _lib_format_memory(to, (size_t)-1, format, more);
    va_end(more);
    return count;
}
