/* sys/utime.h -- sets the time a file was last written. */
#ifndef _INC_UTIME
#define _INC_UTIME

#include <_library.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef _TIME_T_DEFINED
#define _TIME_T_DEFINED
typedef long time_t;
#endif

struct _utimbuf {
    time_t actime;                      /* last read; not kept */
    time_t modtime;                     /* last written */
};
int _LIB_CALL _utime(const char *path, struct _utimbuf *times);     /* null: now */

#if !__STDC__                           /* the older names */
struct utimbuf {
    time_t actime;
    time_t modtime;
};
int _LIB_CALL utime(const char *path, struct utimbuf *times);
#endif

#ifdef __cplusplus
}
#endif

#endif
