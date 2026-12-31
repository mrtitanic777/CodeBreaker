/* wprintf: a text with values in it, to the output */
#include <stdio.h>
#include <wchar.h>
#define WIDE_TEXT
#include "../format/format.h"

int __cdecl wprintf(const wchar_t *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _lib_wide_format_stream(stdout, format, more);
    va_end(more);
    return count;
}
