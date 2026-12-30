/* _mkdir _rmdir _chdir _getcwd _getdcwd _getdrive _chdrive _getdiskfree mkdir rmdir chdir getcwd: folders and drives */
#include <direct.h>
#include <errno.h>
#include <stdlib.h>
#include "open_files.h"

static int done(int error) { return error == 0 ? 0 : _lib_no(error); }

int __cdecl _mkdir(const char *path) { return done(_sys_make_folder(path)); }
int __cdecl _rmdir(const char *path) { return done(_sys_remove_folder(path)); }
int __cdecl _chdir(const char *path) { return done(_sys_change_folder(path)); }

char *__cdecl _getdcwd(int drive, char *to, int size) {
    const size_t needed = _sys_folder(drive, 0, 0);
    if (needed == 0) {
        _doserrno = 15;                 /* there is no such drive */
        errno = EACCES;
        return 0;
    }
    if (to == 0) {
        if (size < 0 || (size_t)size < needed) size = (int)needed;
        to = malloc((size_t)size);
        if (to == 0) {
            errno = ENOMEM;
            return 0;
        }
    } else if (size <= 0 || (size_t)size < needed) {
        errno = ERANGE;
        return 0;
    }
    _sys_folder(drive, to, (size_t)size);
    return to;
}

char *__cdecl _getcwd(char *to, int size) { return _getdcwd(0, to, size); }
int __cdecl _getdrive(void) { return _sys_drive(); }
int __cdecl _chdrive(int drive) { return done(_sys_change_drive(drive)); }

unsigned __cdecl _getdiskfree(unsigned drive, struct _diskfree_t *space) {
    unsigned long found[4];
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

int __cdecl mkdir(const char *path) { return _mkdir(path); }
int __cdecl rmdir(const char *path) { return _rmdir(path); }
int __cdecl chdir(const char *path) { return _chdir(path); }
char *__cdecl getcwd(char *to, int size) { return _getcwd(to, size); }
