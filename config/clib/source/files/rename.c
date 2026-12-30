/* rename: a file or folder renamed */
#include <io.h>
#include "open_files.h"

int __cdecl rename(const char *from, const char *to) {
    const int error = _sys_rename(from, to);
    return error == 0 ? 0 : _lib_no(error);
}
