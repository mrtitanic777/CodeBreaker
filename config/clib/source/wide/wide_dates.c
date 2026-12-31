/* _wasctime _wctime _wstrdate _wstrtime: dates as texts */
#include <time.h>
#include <wchar.h>
#include "../times/times.h"

static wchar_t *widened(wchar_t *to, const char *from) {
    int i;
    for (i = 0; from[i] != 0; ++i) to[i] = from[i];
    to[i] = 0;
    return to;
}

wchar_t *__cdecl _wasctime(const struct tm *when) {
    char date[26];
    _lib_write_date(when, date);
    return widened(_lib_wide_date_room(), date);
}

wchar_t *__cdecl _wctime(const time_t *when) {
    struct tm *calendar = _lib_calendar_room();
    return _lib_local(*when, calendar) ? _wasctime(calendar) : 0;
}

wchar_t *__cdecl _wstrdate(wchar_t *to) {
    char date[9];
    return widened(to, _strdate(date));
}

wchar_t *__cdecl _wstrtime(wchar_t *to) {
    char time[9];
    return widened(to, _strtime(time));
}
