/* _open _sopen _creat: a file opened by its name */
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <stdarg.h>
#include "../character.h"
#include "open_files.h"

static int __cdecl by_name(const void *path, int how, int share, unsigned attributes, long *handle) {
    return SYS(open)((const character *)path, how, share, attributes, handle);
}

/* (the last argument is only there with _O_CREAT) */
static int may_of(int how, va_list more) {
    return how & _O_CREAT ? va_arg(more, int) : 0;
}

int __cdecl NAMED(_open, _wopen)(const character *path, int how, ...) {
    va_list more;
    int may;
    va_start(more, how);
    may = may_of(how, more);
    va_end(more);
    return _lib_open_file(path, how, _SH_DENYNO, may, by_name);
}

int __cdecl NAMED(_sopen, _wsopen)(const character *path, int how, int share, ...) {
    va_list more;
    int may;
    va_start(more, share);
    may = may_of(how, more);
    va_end(more);
    return _lib_open_file(path, how, share, may, by_name);
}

int __cdecl NAMED(_creat, _wcreat)(const character *path, int may) {
    return _lib_open_file(path, _O_CREAT | _O_TRUNC | _O_RDWR, _SH_DENYNO, may, by_name);
}
