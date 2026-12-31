/* _findfirst _findnext _findclose: files that match a name */
#include <io.h>
#include <string.h>
#include "../times/times.h"
#include "open_files.h"

static void fill(struct _finddata_t *to, const struct sys_file *from) {
    to->attrib = from->attributes;
    to->time_create = _lib_time_of_system(&from->made);
    to->time_access = _lib_time_of_system(&from->read);
    to->time_write = _lib_time_of_system(&from->written);
    to->size = from->size;
    strcpy(to->name, from->name);
}

/* (one for both functions, which matters where it is not on the stack) */
long __cdecl _findfirst(const char *path, struct _finddata_t *found) {
    LARGE struct sys_file file;
    ADDRESSED long search;
    const int error = _sys_find(path, SYS_HIDDEN | SYS_SYSTEM | SYS_FOLDER, &search, &file);
    if (error != 0) return _lib_no(error);
    fill(found, &file);
    return search;
}

int __cdecl _findnext(long search, struct _finddata_t *found) {
    LARGE struct sys_file file;
    const int error = search == -1 ? 6 : _sys_find_next(search, &file);
    if (error != 0) return _lib_no(error);
    fill(found, &file);
    return 0;
}

int __cdecl _findclose(long search) {
    const int error = search == -1 ? 6 : _sys_find_close(search);
    return error == 0 ? 0 : _lib_no(error);
}
