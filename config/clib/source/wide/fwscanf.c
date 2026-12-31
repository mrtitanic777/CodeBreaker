/* fwscanf: values from a stream */
#include <stdio.h>
#include <wchar.h>
#define WIDE_TEXT
#include "../format/format.h"

int __cdecl fwscanf(FILE *stream, const wchar_t *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _lib_wide_scan(stream, format, more);
    va_end(more);
    return count;
}
