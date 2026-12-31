/* _lib_local _lib_make_time _lib_time_of_system: the clock of the place */
#include <string.h>
#include "times.h"

int __cdecl _lib_local(time_t when, struct tm *to) {
    ADDRESSED struct moment moment;
    if (when < 0) return 0;
    _lib_zone();
    moment.days = when / 86400L;
    moment.seconds = when % 86400L;
    _lib_add_seconds(&moment, -_timezone);
    _lib_make_calendar(&moment, to);
    if (_lib_is_summer(to)) {
        _lib_add_seconds(&moment, _lib_summer_seconds);
        _lib_make_calendar(&moment, to);
        to->tm_isdst = 1;
    }
    return 1;
}

time_t __cdecl _lib_make_time(struct tm *local) {
    ADDRESSED struct moment moment;
    ADDRESSED struct tm made;
    time_t when;
    if (local->tm_year < -10000 || local->tm_year > 10000) return -1;
    _lib_zone();
    _lib_moment_of(local, &moment);
    if (moment.days < -400 || moment.days > 30000) return -1;
    _lib_make_calendar(&moment, &made);
    if (local->tm_isdst > 0 || (local->tm_isdst < 0 && _lib_is_summer(&made))) _lib_add_seconds(&moment, -_lib_summer_seconds);
    _lib_add_seconds(&moment, _timezone);
    when = _lib_time_of(&moment);
    if (when != -1) _lib_local(when, local);
    return when;
}

time_t __cdecl _lib_time_of_system(const struct sys_time *local) {
    ADDRESSED struct tm t;
    if (local->year == 0) return -1;
    memset(&t, 0, sizeof(t));
    t.tm_year = local->year - 1900;
    t.tm_mon = local->month - 1;
    t.tm_mday = local->day;
    t.tm_hour = local->hour;
    t.tm_min = local->minute;
    t.tm_sec = local->second;
    t.tm_isdst = -1;
    return _lib_make_time(&t);
}
