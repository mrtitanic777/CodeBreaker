/* _snprintf _vsnprintf: a text with values in it, to memory of a size */
#include "format.h"

int __cdecl _vsnprintf(char *to, size_t size, const char *format, va_list more) {
    const int count = _lib_format_memory(to, size, format, more);
    return count < 0 || (size_t)count > size ? -1 : count;
}

int __cdecl _snprintf(char *to, size_t size, const char *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _vsnprintf(to, size, format, more);
    va_end(more);
    return count;
}
