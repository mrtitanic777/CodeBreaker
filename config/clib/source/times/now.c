/* _lib_now _ftime _strdate _strtime: the time now */
#include <string.h>
#include <sys/timeb.h>
#include "times.h"

time_t __cdecl _lib_now(int *thousandths, int *is_summer) {
    ADDRESSED struct sys_time now;
    LARGE struct sys_zone zone;
    ADDRESSED struct moment moment;
    ADDRESSED struct tm t;
    time_t when;
    _sys_now(&now);
    if (thousandths != 0) *thousandths = now.thousandth;
    memset(&t, 0, sizeof(t));
    t.tm_year = now.year - 1900;
    t.tm_mon = now.month - 1;
    t.tm_mday = now.day;
    t.tm_hour = now.hour;
    t.tm_min = now.minute;
    t.tm_sec = now.second;
    t.tm_isdst = -1;
    if (_sys_zone(&zone)) {             /* (the system's own zone tells its clock, whatever TZ says) */
        _lib_moment_of(&t, &moment);
        _lib_add_seconds(&moment, (zone.minutes + (zone.is_summer ? zone.summer : 0)) * 60);
        when = _lib_time_of(&moment);
        _lib_local(when, &t);
    } else {
        when = _lib_make_time(&t);
    }
    if (is_summer != 0) *is_summer = t.tm_isdst > 0;
    return when;
}

void __cdecl _ftime(struct _timeb *to) {
    ADDRESSED int thousandths, is_summer;
    to->time = _lib_now(&thousandths, &is_summer);
    to->millitm = (unsigned short)thousandths;
    to->timezone = (short)(_timezone / 60);
    to->dstflag = (short)is_summer;
}

static char *three(char *to, int a, char between, int b, int c) {
    to[0] = (char)('0' + a / 10);
    to[1] = (char)('0' + a % 10);
    to[3] = (char)('0' + b / 10);
    to[4] = (char)('0' + b % 10);
    to[6] = (char)('0' + c / 10);
    to[7] = (char)('0' + c % 10);
    to[2] = to[5] = between;
    to[8] = 0;
    return to;
}

char *__cdecl _strdate(char *to) {
    ADDRESSED struct sys_time now;
    _sys_now(&now);
    return three(to, now.month, '/', now.day, now.year % 100);
}

char *__cdecl _strtime(char *to) {
    ADDRESSED struct sys_time now;
    _sys_now(&now);
    return three(to, now.hour, ':', now.minute, now.second);
}
