/* cscanf: the older name of _cscanf */
#include <conio.h>
#include "../format/format.h"

int __cdecl cscanf(const char *format, ...) {
    va_list more;
    int count;
    va_start(more, format);
    count = _lib_scan_console(format, more);
    va_end(more);
    return count;
}
