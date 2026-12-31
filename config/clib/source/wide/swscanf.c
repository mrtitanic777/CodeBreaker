/* swscanf: values from a text */
#include <stdio.h>
#include <wchar.h>
#define WIDE_TEXT
#include "../format/format.h"

int __cdecl swscanf(const wchar_t *from, const wchar_t *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _lib_wide_scan_text(from, format, more);
    va_end(more);
    return count;
}
