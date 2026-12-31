/* asctime: a date as text */
#include "times.h"

char *__cdecl asctime(const struct tm *when) {
    char *to = _sys_thread()->date;
    _lib_write_date(when, to);
    return to;
}
