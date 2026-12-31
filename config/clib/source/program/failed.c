/* _lib_failed: errno for an error of the system */
#include <errno.h>
#include <stdlib.h>
#include "../library.h"

static const struct {
    short error, as;
} known[] = {
    {2, ENOENT}, {3, ENOENT}, {15, ENOENT}, {18, ENOENT}, {53, ENOENT}, {67, ENOENT}, {161, ENOENT}, {206, ENOENT},
    {4, EMFILE},
    {5, EACCES}, {16, EACCES}, {65, EACCES}, {82, EACCES}, {83, EACCES}, {108, EACCES}, {132, EACCES}, {158, EACCES}, {167, EACCES},
    {6, EBADF}, {114, EBADF}, {130, EBADF},
    {7, ENOMEM}, {8, ENOMEM}, {9, ENOMEM}, {164, ENOMEM}, {215, ENOMEM}, {1816, ENOMEM},
    {10, E2BIG},
    {11, ENOEXEC},
    {17, EXDEV},
    {80, EEXIST}, {183, EEXIST},
    {89, EAGAIN},
    {109, EPIPE},
    {112, ENOSPC},
    {128, ECHILD}, {129, ECHILD},
#ifdef ENOTEMPTY
    {145, ENOTEMPTY},
#endif
};

void __cdecl _lib_failed(int error) {
    int i;
    _doserrno = error;
    errno = error >= 19 && error <= 36 ? EACCES                 /* the drive: write-protected, not ready, in use */
          : error >= 188 && error <= 202 ? ENOEXEC              /* a program that cannot be started */
          : EINVAL;
    for (i = 0; i < (int)(sizeof(known) / sizeof(known[0])); ++i)
        if (known[i].error == error) errno = known[i].as;
}
