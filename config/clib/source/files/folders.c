/* _mkdir _rmdir _chdir _getcwd _getdcwd _getdrive _chdrive _getdiskfree: folders and drives */
#include <direct.h>
#include <errno.h>
#include <stdlib.h>
#include "../character.h"
#include "open_files.h"

static int done(int error) { return error == 0 ? 0 : _lib_no(error); }

int __cdecl NAMED(_mkdir, _wmkdir)(const character *path) { return done(SYS(make_folder)(path)); }
int __cdecl NAMED(_rmdir, _wrmdir)(const character *path) { return done(SYS(remove_folder)(path)); }
int __cdecl NAMED(_chdir, _wchdir)(const character *path) { return done(SYS(change_folder)(path)); }

character *__cdecl NAMED(_getdcwd, _wgetdcwd)(int drive, character *to, int size) {
    const size_t needed = SYS(folder)(drive, 0, 0);
    if (needed == 0) {
        _doserrno = 15;                 /* there is no such drive */
        errno = EACCES;
        return 0;
    }
    if (to == 0) {
        if (size < 0 || (size_t)size < needed) size = (int)needed;
        to = malloc((size_t)size * sizeof(character));
        if (to == 0) {
            errno = ENOMEM;
            return 0;
        }
    } else if (size <= 0 || (size_t)size < needed) {
        errno = ERANGE;
        return 0;
    }
    SYS(folder)(drive, to, (size_t)size);
    return to;
}

character *__cdecl NAMED(_getcwd, _wgetcwd)(character *to, int size) { return NAMED(_getdcwd, _wgetdcwd)(0, to, size); }

#ifndef WIDE_TEXT                       /* (these have no name) */
int __cdecl _getdrive(void) { return _sys_drive(); }
int __cdecl _chdrive(int drive) { return done(_sys_change_drive(drive)); }

unsigned __cdecl _getdiskfree(unsigned drive, struct _diskfree_t *space) {
    ADDRESSED unsigned long found[4];
    int error;
    if (drive > 26) {
        errno = EINVAL;
        return 87;
    }
    error = _sys_disk_space((int)drive, found);
    if (error != 0) {
        _lib_failed(error);
        return (unsigned)error;
    }
    space->total_clusters = (unsigned)found[0];
    space->avail_clusters = (unsigned)found[1];
    space->sectors_per_cluster = (unsigned)found[2];
    space->bytes_per_sector = (unsigned)found[3];
    return 0;
}
#endif
