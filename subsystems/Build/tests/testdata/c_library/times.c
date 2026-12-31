/* time.h. The zone is always named: without TZ it is that of the computer. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void show(const struct tm *t) {
    if (t == 0) printf("null %d\n", errno);
    else printf("%d-%d-%d %d:%d:%d %d %d %d\n", t->tm_year, t->tm_mon, t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec, t->tm_wday, t->tm_year < 70 ? 0 : t->tm_yday, t->tm_isdst);
    errno = 0;
}

static void formats(const struct tm *t, const char *begin) {
    const char *letter;
    char out[100], format[8];
    for (letter = "aAbBcdHIjmMpSUwWxXyYzZ%"; *letter != 0; ++letter) {
        size_t n;
        sprintf(format, "%s%c|", begin, *letter);
        n = strftime(out, sizeof out, format, t);
        printf("%c=%u:%s ", *letter, n, n != 0 ? out : "");
    }
    printf("\n");
}

int main(void) {
    static const char *const zones[] = {"PST8PDT", "EST5EDT", "GMT0", "CET-1CST", "XYZ-5:30", "ABC4:15:30DEF", "UTC", "AB3", "JST-9", "LONGNAME5LONGDST", "EST+5EDT"};
    static const time_t times[] = {100000,     100001,     86399,      86400,      -1,         68169600L,  951782400L, 951868800L, 2147483647L, 828867599L,
                                   828867600L, 828871200L, 846403199L, 846406800L, 846410400L, 512308800L, 530000000L, 90005400L,  78796799L,   78796800L};
    static const int parts[][7] = {{96, 0, 31, 0, 0, 0, -1},     {96, 1, 30, 0, 0, 0, -1},     {96, 12, 1, 0, 0, 0, -1},   {96, 23, 1, 0, 0, 0, -1},     {96, 0, 0, 0, 0, 0, -1},
                                   {96, 0, 366, 0, 0, 0, 0},     {96, 3, 7, 2, 30, 0, -1},     {96, 3, 7, 2, 30, 0, 0},    {96, 3, 7, 2, 30, 0, 1},      {96, 9, 27, 1, 30, 0, -1},
                                   {96, 9, 27, 1, 30, 0, 0},     {96, 9, 27, 1, 30, 0, 1},     {96, 6, 1, 25, 61, 61, -1}, {96, 6, 1, -25, -61, -61, -1}, {69, 11, 31, 16, 0, 0, -1},
                                   {69, 11, 31, 15, 59, 59, -1}, {138, 0, 18, 19, 14, 7, -1},  {138, 0, 18, 19, 14, 8, -1}, {140, 0, 1, 0, 0, 0, -1},     {70, 0, 1, 0, 0, 0, -1},
                                   {96, 24, 1, 0, 0, 0, -1},     {96, 6, 1, 12, 0, 0, 0},      {96, 0, 1, 12, 0, 0, 1},    {0, 0, 1, 0, 0, 0, -1},       {99, 11, 31, 23, 59, 60, -1}};
    char text[60];
    struct tm t;
    time_t v;
    int i, k;
    for (i = 0; i < 11; ++i) {
        sprintf(text, "TZ=%s", zones[i]);
        _putenv(text);
        _tzset();
        printf("%s: %ld %d [%s] [%s]\n", text, _timezone, _daylight, _tzname[0], _tzname[1]);
        for (k = 0; k < 20; ++k) show(localtime(&times[k]));
    }
    _putenv("TZ=PST8PDT");
    tzset();
    printf("%ld %d %s\n", timezone, daylight, tzname[1]);
    for (i = 0; i < 20; ++i) {
        const struct tm *utc = gmtime(&times[i]);
        const char *line;
        show(utc);
        if (utc != 0) {
            t = *utc;
            printf("%s", asctime(&t));
            v = mktime(&t);
            printf("%ld ", v);
            show(&t);
        }
        line = ctime(&times[i]);
        printf("%s", line != 0 ? line : "null\n");
    }
    for (i = 0; i < (int)(sizeof parts / sizeof parts[0]); ++i) {
        memset(&t, 0, sizeof t);
        t.tm_year = parts[i][0], t.tm_mon = parts[i][1], t.tm_mday = parts[i][2], t.tm_hour = parts[i][3], t.tm_min = parts[i][4], t.tm_sec = parts[i][5], t.tm_isdst = parts[i][6];
        v = mktime(&t);
        printf("%d: %ld ", i, v);
        show(&t);
    }
    for (i = 0; i < 20; i += 3) {
        if (times[i] < 0) continue;
        t = *localtime(&times[i]);
        formats(&t, "%");
        formats(&t, "%#");
    }
    for (i = 0; i < 12; ++i) {
        const size_t n = strftime(text, i, "%Y-%m-%d", &t);
        printf("%u%s ", n, n != 0 ? text : "");
    }
    printf("%u\n", strftime(text, sizeof text, "", &t));
    printf("%g %g %d\n", difftime(5, 7), difftime(2147483647L, 0), CLOCKS_PER_SEC);
    printf("%d %d\n", clock() >= 0, time(&v) == v);
    return 0;
}
