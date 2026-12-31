/* sys/timeb.h -- the time with thousandths of a second. */
#ifndef _INC_TIMEB
#define _INC_TIMEB

#include <_library.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef _TIME_T_DEFINED
#define _TIME_T_DEFINED
typedef long time_t;
#endif

struct _timeb {
    time_t time;
    unsigned short millitm;
    short timezone;                     /* minutes behind Greenwich, in winter */
    short dstflag;                      /* not 0: it is summer time */
};
void _LIB_CALL _ftime(struct _timeb *now);

#if !__STDC__                           /* the older names */
struct timeb {
    time_t time;
    unsigned short millitm;
    short timezone;
    short dstflag;
};
void _LIB_CALL ftime(struct timeb *now);
#endif

#ifdef __cplusplus
}
#endif

#endif
