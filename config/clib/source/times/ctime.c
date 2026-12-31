/* ctime: a time as the date of the place */
#include "times.h"

char *__cdecl ctime(const time_t *when) {
    struct tm *calendar = _lib_calendar_room();
    char *date = _lib_date_room();
    if (!_lib_local(*when, calendar)) return 0;
    _lib_write_date(calendar, date);
    return date;
}
