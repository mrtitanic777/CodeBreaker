/* ctime: a time as the date of the place */
#include "times.h"

char *__cdecl ctime(const time_t *when) {
    struct thread *mine = _sys_thread();
    if (!_lib_local(*when, &mine->calendar)) return 0;
    _lib_write_date(&mine->calendar, mine->date);
    return mine->date;
}
