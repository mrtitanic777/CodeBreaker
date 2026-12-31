/* _utime: sets the time a file was last written */
#include <errno.h>
#include <sys/utime.h>
#include "../times/times.h"
#include "open_files.h"

int __cdecl _utime(const char *path, struct _utimbuf *times) {
    ADDRESSED struct tm t;
    ADDRESSED struct sys_time written;
    ADDRESSED long handle;
    int error;
    error = _sys_open(path, SYS_READ | SYS_WRITE, 0x40, 0, &handle);
    if (error != 0) return _lib_no(error);
    if (!_lib_local(times == 0 ? _lib_now(0, 0) : times->modtime, &t)) {
        _sys_close(handle);
        errno = EINVAL;
        return -1;
    }
    written.year = t.tm_year + 1900;
    written.month = t.tm_mon + 1;
    written.day = t.tm_mday;
    written.hour = t.tm_hour;
    written.minute = t.tm_min;
    written.second = t.tm_sec;
    written.thousandth = 0;
    error = _sys_set_written(handle, &written);
    _sys_close(handle);
    return error == 0 ? 0 : _lib_no(error);
}
