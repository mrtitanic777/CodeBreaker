/* localtime: the calendar of the place */
#include "times.h"

struct tm *__cdecl localtime(const time_t *when) {
    struct tm *to = _lib_calendar_room();
    return _lib_local(*when, to) ? to : 0;
}
