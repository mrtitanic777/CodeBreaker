/* asctime: a date as text */
#include "times.h"

char *__cdecl asctime(const struct tm *when) {
    char *to = _lib_date_room();
    _lib_write_date(when, to);
    return to;
}
