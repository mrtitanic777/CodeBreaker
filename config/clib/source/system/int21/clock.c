/* _sys_now _sys_ticks _sys_zone _int21_time: the clock */
#include "int21.h"

void __cdecl _int21_time(unsigned date, unsigned time, struct sys_time *to) {
    to->year = 0;
    if (date == 0) return;
    to->year = 1980 + (int)(date >> 9);
    to->month = (int)(date >> 5 & 15);
    to->day = (int)(date & 31);
    to->hour = (int)(time >> 11);
    to->minute = (int)(time >> 5 & 63);
    to->second = (int)(time & 31) * 2;
    to->thousandth = 0;
}

/* (the date is asked twice: the day may end between the two questions) */
void __cdecl _sys_now(struct sys_time *now) {
    struct registers r = {0};
    int day;
    do {
        r.ax = 0x2a00;
        _int21(&r);
        now->year = (int)r.cx;
        now->month = (int)(r.dx >> 8);
        now->day = day = (int)(r.dx & 0xff);
        r.ax = 0x2c00;
        _int21(&r);
        now->hour = (int)(r.cx >> 8);
        now->minute = (int)(r.cx & 0xff);
        now->second = (int)(r.dx >> 8);
        now->thousandth = (int)(r.dx & 0xff) * 10;
        r.ax = 0x2a00;
        _int21(&r);
    } while ((int)(r.dx & 0xff) != day);
}

unsigned long __cdecl _sys_ticks(void) {
    static int day;
    static unsigned long before;        /* the days that ended since the first question */
    ADDRESSED struct sys_time now;
    _sys_now(&now);
    if (day != 0 && day != now.day) before += 86400000UL;
    day = now.day;
    return before + (((unsigned long)now.hour * 60 + now.minute) * 60 + now.second) * 1000 + now.thousandth;
}

int __cdecl _sys_zone(struct sys_zone *zone) {
    zone = zone;
    return 0;
}
