/* _lib_wide_format_stream: a text with values in it, to a stream */
#define WIDE_TEXT
#include "../format/format.h"
#include "wide_streams.h"

int __cdecl _lib_wide_format_stream(FILE *stream, const wchar_t *format, va_list more) {
    int count;
    _lib_hold(stream);
    count = _lib_wide_format_to(_lib_write_wide, stream, format, more);
    _lib_let_go(stream);
    return count;
}
