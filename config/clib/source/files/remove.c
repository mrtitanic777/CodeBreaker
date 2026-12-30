/* remove: a file deleted */
#include <io.h>
#include "open_files.h"

int __cdecl remove(const char *path) {
    const int error = _sys_delete(path);
    return error == 0 ? 0 : _lib_no(error);
}
