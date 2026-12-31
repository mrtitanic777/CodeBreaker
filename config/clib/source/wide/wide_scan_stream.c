/* _lib_wide_scan: values from a stream */
#define WIDE_TEXT
#include "../format/format.h"
#include "wide_streams.h"

static int __cdecl next(void *from) { return _lib_get_wide(from); }
static int __cdecl back(int c, void *from) { return _lib_unget_wide(c, from); }

int __cdecl _lib_wide_scan(FILE *stream, const wchar_t *format, va_list more) {
    int stored;
    _lib_hold(stream);
    stored = _lib_wide_scan_from(next, back, stream, format, more);
    _lib_let_go(stream);
    return stored;
}
