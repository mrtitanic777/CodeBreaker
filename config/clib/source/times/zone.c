/* _tzset _timezone _daylight _tzname _lib_zone _lib_is_summer _lib_summer_seconds: the time of the place */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "times.h"

/* (until something sets them: the west coast of America, as with Microsoft's) */
long _LIB_NEAR _timezone = 28800;
int _LIB_NEAR _daylight = 1;
static char winter[64] = "PST", summer[64] = "PDT";
char *_LIB_NEAR _tzname[2] = {winter, summer};
long _lib_summer_seconds = 3600;

/* The rule of the system, when the variable TZ does not say it. */
static struct sys_zone zone;
static int is_systems;
static int is_known;

static long number(const char **text) {
    long value = 0;
    while (isdigit((unsigned char)**text)) value = value * 10 + *(*text)++ - '0';
    return value;
}

static void name(char *to, const char **text) {
    int i = 0;
    while (i < 3 && **text != 0) to[i++] = *(*text)++;
    to[i] = 0;
}

/* NNN[+-]HH[:MM[:SS]][DDD]: the name in winter, how far behind Greenwich it is, the name in summer if there is one. */
static void read(const char *from) {
    ADDRESSED const char *text;
    long seconds;
    int is_ahead;
    text = from;
    name(winter, &text);
    is_ahead = *text == '-';
    if (*text == '-' || *text == '+') ++text;
    seconds = number(&text) * 3600;
    if (*text == ':') {
        ++text;
        seconds += number(&text) * 60;
        if (*text == ':') {
            ++text;
            seconds += number(&text);
        }
    }
    _timezone = is_ahead ? -seconds : seconds;
    _daylight = *text;
    name(summer, &text);
    _lib_summer_seconds = 3600;
}

void __cdecl _tzset(void) {
    const char *text = getenv("TZ");
    is_known = 1;
    is_systems = 0;
    if (text != 0 && *text != 0) {
        read(text);
        return;
    }
    if (!_sys_zone(&zone)) return;
    is_systems = 1;
    _timezone = zone.minutes * 60;
    _daylight = zone.to_summer.month != 0;
    _lib_summer_seconds = -zone.summer * 60;
    strcpy(winter, zone.names[0]);
    strcpy(summer, zone.names[1]);
}

void __cdecl _lib_zone(void) {
    if (!is_known) _tzset();
}

/* The day of the year on which the clock is changed. */
static int day_of(const struct sys_change *change, int year) {
    const long begin = _lib_days_before(year, 0), month = _lib_days_before(year, change->month - 1), after = _lib_days_before(year, change->month);
    long day;
    if (change->year != 0) return (int)(month + change->day - 1 - begin);
    day = month + (change->weekday - (month % 7 + 11) % 7 + 7) % 7 + 7 * (change->day - 1);
    while (day >= after) day -= 7;
    return (int)(day - begin);
}

int __cdecl _lib_is_summer(const struct tm *t) {
    /* America's: from the last Sunday of April, since 1987 the first, at 2 to the last Sunday of October at 2. */
    static const struct sys_change april = {0, 4, 0, 1, 2, 0}, old_april = {0, 4, 0, 5, 2, 0}, october = {0, 10, 0, 5, 2, 0};
    const struct sys_change *from = t->tm_year < 87 ? &old_april : &april, *to = &october;
    long now, begins, ends;
    if (_daylight == 0) return 0;
    if (is_systems) {
        from = &zone.to_summer;
        to = &zone.to_winter;
        if ((from->year != 0 && from->year != t->tm_year + 1900) || (to->year != 0 && to->year != t->tm_year + 1900)) return 0;
    }
    now = t->tm_yday * 86400L + t->tm_hour * 3600L + t->tm_min * 60 + t->tm_sec;
    begins = day_of(from, t->tm_year) * 86400L + from->hour * 3600L + from->minute * 60;
    ends = day_of(to, t->tm_year) * 86400L + to->hour * 3600L + to->minute * 60 - _lib_summer_seconds;
    return begins < ends ? now >= begins && now < ends : now >= begins || now < ends;       /* (the south: summer goes over the new year) */
}
