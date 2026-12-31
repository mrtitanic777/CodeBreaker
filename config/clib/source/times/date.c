/* _lib_write_date _lib_day_names _lib_month_names: "Fri Dec 30 14:05:59 1994" */
#include "times.h"

const char _lib_day_names[] = "SunMonTueWedThuFriSat", _lib_month_names[] = "JanFebMarAprMayJunJulAugSepOctNovDec";

static char *two(char *to, int value, char behind) {
    to[0] = (char)('0' + value / 10 % 10);
    to[1] = (char)('0' + value % 10);
    to[2] = behind;
    return to + 3;
}

static char *part(char *to, const char *names, int number, int count) {
    int i;
    for (i = 0; i < 3; ++i) *to++ = (char)(number >= 0 && number < count ? names[3 * number + i] : '?');
    *to++ = ' ';
    return to;
}

void __cdecl _lib_write_date(const struct tm *when, char to[26]) {
    const int year = when->tm_year + 1900;
    to = part(to, _lib_day_names, when->tm_wday, 7);
    to = part(to, _lib_month_names, when->tm_mon, 12);
    to = two(to, when->tm_mday, ' ');
    to = two(to, when->tm_hour, ':');
    to = two(to, when->tm_min, ':');
    to = two(to, when->tm_sec, ' ');
    two(to, year / 100, 0);
    two(to + 2, year % 100, '\n');
    to[5] = 0;
}
