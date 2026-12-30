/* _lib_failed: errno for an error of the system */
#include <errno.h>
#include <stdlib.h>
#include "../library.h"

void __cdecl _lib_failed(int error) {
    int as;
    switch (error) {
    case 2: case 3: case 15: case 18: case 53: case 67: case 161: case 206: as = ENOENT; break;   /* no such file, path, drive, share */
    case 4: as = EMFILE; break;
    case 5: case 16: case 65: case 82: case 83: case 108: case 132: case 158: case 167: as = EACCES; break;
    case 6: case 114: case 130: as = EBADF; break;
    case 7: case 8: case 9: case 164: case 215: case 1816: as = ENOMEM; break;
    case 10: as = E2BIG; break;
    case 11: as = ENOEXEC; break;
    case 17: as = EXDEV; break;
    case 80: case 183: as = EEXIST; break;
    case 89: as = EAGAIN; break;
    case 109: as = EPIPE; break;
    case 112: as = ENOSPC; break;
    case 128: case 129: as = ECHILD; break;
#ifdef ENOTEMPTY
    case 145: as = ENOTEMPTY; break;
#endif
    default:
        as = error >= 19 && error <= 36 ? EACCES                 /* the drive: write-protected, not ready, in use */
           : error >= 188 && error <= 202 ? ENOEXEC              /* a program that cannot be started */
           : EINVAL;
    }
    _doserrno = error;
    errno = as;
}
