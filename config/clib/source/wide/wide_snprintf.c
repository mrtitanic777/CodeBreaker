/* _snwprintf _vsnwprintf: a text with values in it, to memory of a size */
#include <stdio.h>
#include <wchar.h>
#define WIDE_TEXT
#include "../format/format.h"

int __cdecl _vsnwprintf(wchar_t *to, size_t size, const wchar_t *format, va_list more) {
    const int count = _lib_wide_format_memory(to, size, format, more);
    return count < 0 || (size_t)count > size ? -1 : count;
}

int __cdecl _snwprintf(wchar_t *to, size_t size, const wchar_t *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _vsnwprintf(to, size, format, more);
    va_end(more);
    return count;
}
