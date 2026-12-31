/* cprintf: the older name of _cprintf */
#include <conio.h>
#include "../format/format.h"

int __cdecl cprintf(const char *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _lib_format_console(format, more);
    va_end(more);
    return count;
}
