/* _findfirst _findnext _findclose: files that match a name */
#include <io.h>
#include <string.h>
#include "../character.h"
#include "../times/times.h"
#include "open_files.h"

static void fill(struct NAMED(_finddata_t, _wfinddata_t) *to, const struct NAMED(sys_file, sys_wide_file) *from) {
    to->attrib = from->attributes;
    to->time_create = _lib_time_of_system(&from->made);
    to->time_access = _lib_time_of_system(&from->read);
    to->time_write = _lib_time_of_system(&from->written);
    to->size = from->size;
    STR(cpy)(to->name, from->name);
}

/* (one for both functions, which matters where it is not on the stack) */
long __cdecl NAMED(_findfirst, _wfindfirst)(const character *path, struct NAMED(_finddata_t, _wfinddata_t) *found) {
    LARGE struct NAMED(sys_file, sys_wide_file) file;
    ADDRESSED long search;
    const int error = SYS(find)(path, SYS_HIDDEN | SYS_SYSTEM | SYS_FOLDER, &search, &file);
    if (error != 0) return _lib_no(error);
    fill(found, &file);
    return search;
}

int __cdecl NAMED(_findnext, _wfindnext)(long search, struct NAMED(_finddata_t, _wfinddata_t) *found) {
    LARGE struct NAMED(sys_file, sys_wide_file) file;
    const int error = search == -1 ? 6 : SYS(find_next)(search, &file);
    if (error != 0) return _lib_no(error);
    fill(found, &file);
    return 0;
}

#ifndef WIDE_TEXT
int __cdecl _findclose(long search) {
    const int error = search == -1 ? 6 : _sys_find_close(search);
    return error == 0 ? 0 : _lib_no(error);
}
#endif
