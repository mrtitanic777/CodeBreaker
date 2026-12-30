/* remove rename _unlink _access _chmod unlink access chmod: files by their names */
#include <errno.h>
#include <io.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "open_files.h"

static int done(int error) { return error == 0 ? 0 : _lib_no(error); }

int __cdecl remove(const char *path) { return done(_sys_delete(path)); }
int __cdecl _unlink(const char *path) { return remove(path); }
int __cdecl rename(const char *from, const char *to) { return done(_sys_rename(from, to)); }

/* `how`: 0 it is there, 2 it may be written, 4 read, which is always so. */
int __cdecl _access(const char *path, int how) {
    unsigned attributes;
    const int error = _sys_attributes(path, &attributes);
    if (error != 0) return _lib_no(error);
    if ((how & 2) && (attributes & SYS_READ_ONLY)) return _lib_no(5);
    return 0;
}

int __cdecl _chmod(const char *path, int may) {
    unsigned attributes;
    const int error = _sys_attributes(path, &attributes);
    if (error != 0) return _lib_no(error);
    return done(_sys_set_attributes(path, may & _S_IWRITE ? attributes & ~SYS_READ_ONLY : attributes | SYS_READ_ONLY));
}

int __cdecl unlink(const char *path) { return remove(path); }
int __cdecl access(const char *path, int how) { return _access(path, how); }
int __cdecl chmod(const char *path, int may) { return _chmod(path, may); }
