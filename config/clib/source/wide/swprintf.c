/* swprintf: a text with values in it, to memory */
#include <stdio.h>
#include <wchar.h>
#define WIDE_TEXT
#include "../format/format.h"

int __cdecl swprintf(wchar_t *to, const wchar_t *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _lib_wide_format_memory(to, (size_t)-1, format, more);
    va_end(more);
    return count;
}
