/* fputws: a text written */
#include "wide_streams.h"

int __cdecl fputws(const wchar_t *text, FILE *stream) {
    size_t length = 0, written;
    while (text[length] != 0) ++length;
    _lib_hold(stream);
    written = _lib_write_wide(text, length, stream);
    _lib_let_go(stream);
    return written == length ? 0 : EOF;
}
