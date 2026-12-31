/* _lib_scan: values from a stream */
#include "format.h"

static int __cdecl next(void *from) { return _lib_get(from); }
static int __cdecl back(int c, void *from) { return _lib_unget(c, from); }

int __cdecl _lib_scan(FILE *stream, const char *format, va_list more) {
    int stored;
    _lib_hold(stream);
    stored = _lib_scan_from(next, back, stream, format, more);
    _lib_let_go(stream);
    return stored;
}
