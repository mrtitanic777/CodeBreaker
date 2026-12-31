/* time.h -- the date and the time of day. */
#ifndef _INC_TIME
#define _INC_TIME

#include <stddef.h>
#define _WIDE_TIMES
#include <_wide.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef _TIME_T_DEFINED
#define _TIME_T_DEFINED
typedef long time_t;                    /* seconds since the beginning of 1970 in Greenwich */
#endif

#ifndef _CLOCK_T_DEFINED
#define _CLOCK_T_DEFINED
typedef long clock_t;
#endif
#define CLOCKS_PER_SEC 1000

#ifndef _TM_DEFINED
#define _TM_DEFINED
struct tm {
    int tm_sec, tm_min, tm_hour;
    int tm_mday;                        /* from 1 */
    int tm_mon;                         /* from 0 */
    int tm_year;                        /* since 1900 */
    int tm_wday;                        /* since Sunday */
    int tm_yday;                        /* since the first of January */
    int tm_isdst;                       /* summer time: more than 0; not known: less */
};
#endif

time_t _LIB_CALL time(time_t *too);
clock_t _LIB_CALL clock(void);          /* since the program began */
double _LIB_CALL difftime(time_t later, time_t earlier);
time_t _LIB_CALL mktime(struct tm *local);
struct tm *_LIB_CALL gmtime(const time_t *when);
struct tm *_LIB_CALL localtime(const time_t *when);
char *_LIB_CALL asctime(const struct tm *when);
char *_LIB_CALL ctime(const time_t *when);
size_t _LIB_CALL strftime(char *to, size_t size, const char *format, const struct tm *when);

/* Not in standard C: */
extern int _LIB_NEAR _daylight;                   /* not 0: the place has summer time */
extern long _LIB_NEAR _timezone;                  /* seconds behind Greenwich, in winter */
extern char *_LIB_NEAR _tzname[2];
void _LIB_CALL _tzset(void);            /* sets these from the variable TZ, or from what the system says */
char *_LIB_CALL _strdate(char *to);     /* "12/30/94" */
char *_LIB_CALL _strtime(char *to);     /* "14:05:59" */
#ifndef _LIB_16
/* The computer's own clock, as local time; the milliseconds are apart. _setsystime gives 0, or Windows' number of the error. */
unsigned int _LIB_CALL _getsystime(struct tm *to);
unsigned int _LIB_CALL _setsystime(struct tm *time, unsigned int milliseconds);
#endif

#if !__STDC__                           /* the older names */
#define CLK_TCK CLOCKS_PER_SEC
extern int _LIB_NEAR daylight;
extern long _LIB_NEAR timezone;
extern char *_LIB_NEAR tzname[2];
void _LIB_CALL tzset(void);
#endif

#ifdef __cplusplus
}
#endif

#endif
