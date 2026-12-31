/* _lib_calendar_room _lib_date_room _lib_wide_date_room: where gmtime, localtime, asctime and ctime leave what they give */
#include "times.h"

#ifdef _SYS_HAS_THREADS
struct tm *__cdecl _lib_calendar_room(void) { return &_sys_thread()->calendar; }
char *__cdecl _lib_date_room(void) { return _sys_thread()->date; }
wchar_t *__cdecl _lib_wide_date_room(void) { return _sys_thread()->wide_date; }
#else
static struct tm calendar;
static char date[26];
struct tm *__cdecl _lib_calendar_room(void) { return &calendar; }
char *__cdecl _lib_date_room(void) { return date; }
#endif
