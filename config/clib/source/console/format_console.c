/* _lib_format_console: what _cprintf does */
#include "../format/format.h"

static size_t __cdecl show(const char *from, size_t count, FILE *stream) {
    size_t done = 0;
    (void)stream;
    while (done < count && _sys_show(from[done])) ++done;
    return done;
}

int __cdecl _lib_format_console(const char *format, va_list more) { return _lib_format_to(show, 0, format, more); }
