/* _wremove _wrename: a file deleted; a file or folder renamed */
#include <wchar.h>
#include "../../files/open_files.h"

int __cdecl _wremove(const wchar_t *path) {
    const int error = _sys_wide_delete(path);
    return error == 0 ? 0 : _lib_no(error);
}

int __cdecl _wrename(const wchar_t *from, const wchar_t *to) {
    const int error = _sys_wide_rename(from, to);
    return error == 0 ? 0 : _lib_no(error);
}
