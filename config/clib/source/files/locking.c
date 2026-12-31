/* _locking: a part of a file for one program alone */
#include <errno.h>
#include <io.h>
#include <stdlib.h>
#include <sys/locking.h>
#include "open_files.h"

/* From where the file is read or written. _LK_LOCK asks ten times, a second apart. */
int __cdecl _locking(int file, int how, long count) {
    struct open_file *f = _lib_file(file);
    int error, i;
    ADDRESSED long place;
    if (f == 0) return -1;
    error = _sys_seek(f->handle, 0, 1, &place);
    for (i = 0; error == 0; ++i) {
        error = _sys_lock_part(f->handle, place, count, how != _LK_UNLCK);
        if (error == 0) return 0;
        if ((how == _LK_LOCK || how == _LK_RLCK) && i < 9) {
            _sys_sleep(1000);
            error = 0;
        } else if (how == _LK_LOCK || how == _LK_RLCK) {
            _doserrno = error;
            errno = EDEADLOCK;
            return -1;
        }
    }
    return _lib_no(error);
}
