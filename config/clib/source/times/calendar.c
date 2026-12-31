/* _lib_days_before _lib_make_calendar _lib_moment_of _lib_add_seconds _lib_time_of: seconds and the calendar */
#include "times.h"

#define DAY 86400L

/* (a year here begins with March, so that the leap day is its last; 400 years have 146097 days) */
long __cdecl _lib_days_before(long year, long month) {
    long ages;
    year += month / 12;
    month %= 12;
    if (month < 0) {
        month += 12;
        --year;
    }
    month -= 2;
    if (month < 0) {
        month += 12;
        --year;
    }
    year += 1900;
    ages = year / 400;
    year %= 400;
    if (year < 0) {
        year += 400;
        --ages;
    }
    return ages * 146097L + year * 365 + year / 4 - year / 100 + (month * 153 + 2) / 5 - 719468L;
}

void __cdecl _lib_make_calendar(const struct moment *moment, struct tm *to) {
    long year = 70 + moment->days / 366, month = 0;
    if (moment->days < 0) --year;
    while (_lib_days_before(year + 1, 0) <= moment->days) ++year;
    to->tm_yday = (int)(moment->days - _lib_days_before(year, 0));
    month = to->tm_yday / 31;                                   /* (or the one after it) */
    if (month < 11 && _lib_days_before(year, month + 1) <= moment->days) ++month;
    to->tm_year = (int)year;
    to->tm_mon = (int)month;
    to->tm_mday = (int)(moment->days - _lib_days_before(year, month)) + 1;
    to->tm_wday = (int)((moment->days % 7 + 11) % 7);           /* the first was a Thursday */
    to->tm_hour = (int)(moment->seconds / 3600);
    to->tm_min = (int)(moment->seconds / 60 % 60);
    to->tm_sec = (int)(moment->seconds % 60);
    to->tm_isdst = 0;
}

/* `value` and what is carried over from the field before it; what goes beyond `limit` is carried to the next. */
static int carry(int value, long *over, int limit) {
    long rest = value % limit + *over;                          /* (this has room, whatever the value) */
    *over = value / limit + rest / limit;
    rest %= limit;
    if (rest < 0) {
        rest += limit;
        --*over;
    }
    return (int)rest;
}

void __cdecl _lib_moment_of(const struct tm *from, struct moment *to) {
    ADDRESSED long over;
    long second, minute, hour;
    over = 0;
    second = carry(from->tm_sec, &over, 60);
    minute = carry(from->tm_min, &over, 60);
    hour = carry(from->tm_hour, &over, 24);
    to->seconds = hour * 3600 + minute * 60 + second;
    to->days = _lib_days_before(from->tm_year, from->tm_mon) + over + from->tm_mday - 1;
}

void __cdecl _lib_add_seconds(struct moment *moment, long seconds) {
    moment->days += seconds / DAY;
    moment->seconds += seconds % DAY;
    if (moment->seconds < 0) {
        moment->seconds += DAY;
        --moment->days;
    } else if (moment->seconds >= DAY) {
        moment->seconds -= DAY;
        ++moment->days;
    }
}

time_t __cdecl _lib_time_of(const struct moment *moment) {
    if (moment->days < 0 || moment->days > 24855 || (moment->days == 24855 && moment->seconds > 11647)) return -1;
    return moment->days * DAY + moment->seconds;
}
