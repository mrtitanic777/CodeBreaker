/* times.h -- seconds and the calendar. */
#ifndef TIMES_H
#define TIMES_H

#include "../library.h"

/* A moment as days since the beginning of 1970 and seconds of that day, 0 to 86399. (A time_t has no room for all of them.) */
struct moment {
    long days, seconds;
};

/* The days from the beginning of 1970 to that of `month`, which counts from 0 and may be any; `year` since 1900. */
long __cdecl _lib_days_before(long year, long month);
void __cdecl _lib_make_calendar(const struct moment *moment, struct tm *to);
/* The moment that the fields of `from` say, whatever they are, without regard to the place. */
void __cdecl _lib_moment_of(const struct tm *from, struct moment *to);
/* Moves it by up to some days. */
void __cdecl _lib_add_seconds(struct moment *moment, long seconds);
/* As a time_t; -1 if it has no room or is before 1970. */
time_t __cdecl _lib_time_of(const struct moment *moment);

/* _tzset, once, for a program that did not call it. */
void __cdecl _lib_zone(void);
/* Whether it is summer time when the clock in winter time shows this; and how many seconds the clock is ahead then. */
int __cdecl _lib_is_summer(const struct tm *in_winter);
extern long _lib_summer_seconds;

/* The place's calendar at that moment. 0: it is before 1970. */
int __cdecl _lib_local(time_t when, struct tm *to);
/* The moment that the clock of the place shows this; the fields are made right. -1: there is none. */
time_t __cdecl _lib_make_time(struct tm *local);
time_t __cdecl _lib_time_of_system(const struct sys_time *local);
/* The time now; `thousandths` and `is_summer` may be null. */
time_t __cdecl _lib_now(int *thousandths, int *is_summer);

void __cdecl _lib_write_date(const struct tm *when, char to[26]);

/* What gmtime and localtime give, 26 characters for asctime and ctime: each thread's own. */
struct tm *__cdecl _lib_calendar_room(void);
char *__cdecl _lib_date_room(void);
#ifdef _SYS_HAS_THREADS
wchar_t *__cdecl _lib_wide_date_room(void);      /* ... for _wasctime and _wctime */
#endif

#endif
