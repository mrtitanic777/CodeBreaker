/* _unlink _access _chmod: files by their names */
#include <errno.h>
#include <io.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "open_files.h"

static int done(int error) { return error == 0 ? 0 : _lib_no(error); }

int __cdecl _unlink(const char *path) { return done(_sys_delete(path)); }

/* `how`: 0 it is there, 2 it may be written, 4 read, which is always so. */
int __cdecl _access(const char *path, int how) {
    ADDRESSED unsigned attributes;
    const int error = _sys_attributes(path, &attributes);
    if (error != 0) return _lib_no(error);
    if ((how & 2) && (attributes & SYS_READ_ONLY)) return _lib_no(5);
    return 0;
}

int __cdecl _chmod(const char *path, int may) {
    ADDRESSED unsigned attributes;
    const int error = _sys_attributes(path, &attributes);
    if (error != 0) return _lib_no(error);
    return done(_sys_set_attributes(path, may & _S_IWRITE ? attributes & ~SYS_READ_ONLY : attributes | SYS_READ_ONLY));
}
