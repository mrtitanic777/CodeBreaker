/* gmtime: the calendar in Greenwich */
#include "times.h"

struct tm *__cdecl gmtime(const time_t *when) {
    struct tm *to = _lib_calendar_room();
    ADDRESSED struct moment moment;
    if (*when < 0) return 0;
    moment.days = *when / 86400L;
    moment.seconds = *when % 86400L;
    _lib_make_calendar(&moment, to);
    return to;
}
