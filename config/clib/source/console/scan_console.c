/* _lib_scan_console: what _cscanf does */
#include <conio.h>
#include "../format/format.h"

static int __cdecl next(void *from) {
    (void)from;
    return _getche();
}
static int __cdecl back(int c, void *from) {
    (void)from;
    return _ungetch(c);
}

int __cdecl _lib_scan_console(const char *format, va_list more) { return _lib_scan_from(next, back, 0, format, more); }
