/* _open _sopen _creat _close _dup _dup2 _umask _fmode open sopen creat close dup dup2 umask: files opened and closed */
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <stdarg.h>
#include <stdlib.h>
#include "open_files.h"

#define MAY_WRITE 0x80                  /* _S_IWRITE (sys/stat.h) */

int _fmode;                             /* _O_TEXT, _O_BINARY; 0: text */
static int not_allowed;

int __cdecl _umask(int may_not) {
    const int before = not_allowed;
    not_allowed = may_not & 0x180;
    return before;
}

/* A text that is read and written is to go on where its ^Z stands. */
static int without_mark(long handle) {
    char last;
    size_t read;
    long place;
    int error;
    if (_sys_seek(handle, -1, 2, &place) != 0) return 0;        /* (an empty file) */
    error = _sys_read(handle, &last, 1, &read);
    if (error == 0 && read == 1 && last == 0x1a) {
        error = _sys_seek(handle, -1, 2, &place);
        if (error == 0) error = _sys_cut(handle);
    }
    return error != 0 ? error : _sys_seek(handle, 0, 0, &place);
}

static int open_it(const char *path, int how, int share, int may) {
    int system_how = 0, flags = 0, error, kind, number;
    unsigned attributes = 0;
    long handle;
    if (!(how & _O_BINARY) && ((how & _O_TEXT) || _fmode != _O_BINARY)) flags |= IS_TEXT;
    if (how & _O_APPEND) flags |= APPENDS;
    switch (how & (_O_RDONLY | _O_WRONLY | _O_RDWR)) {
    case _O_RDONLY: system_how = SYS_READ; break;
    case _O_WRONLY: system_how = SYS_WRITE; break;
    case _O_RDWR: system_how = SYS_READ | SYS_WRITE; break;
    default: return _lib_no(87);
    }
    if (how & _O_CREAT) {
        system_how |= SYS_CREATE;
        if (how & _O_EXCL) system_how |= SYS_NEW;
        if (!(may & ~not_allowed & MAY_WRITE)) attributes = SYS_READ_ONLY;
    }
    if (how & _O_TRUNC) system_how |= SYS_EMPTY;
    if (how & _O_NOINHERIT) system_how |= SYS_NOT_INHERITED;
    if (how & _O_TEMPORARY) system_how |= SYS_DELETE;
    error = _sys_open(path, system_how, share, attributes, &handle);
    if (error != 0) return _lib_no(error);
    kind = _sys_kind(handle);
    if (kind == SYS_DEVICE) flags |= IS_DEVICE;
    else if (kind == SYS_PIPE) flags |= IS_PIPE;
    else if ((flags & IS_TEXT) && (how & _O_RDWR)) error = without_mark(handle);
    number = error != 0 ? _lib_no(error) : _lib_new_file(handle, flags);
    if (number < 0) _sys_close(handle);
    return number;
}

/* (the last argument is only there with _O_CREAT) */
static int may_of(int how, va_list more) {
    return how & _O_CREAT ? va_arg(more, int) : 0;
}

int __cdecl _open(const char *path, int how, ...) {
    va_list more;
    int may;
    va_start(more, how);
    may = may_of(how, more);
    va_end(more);
    return open_it(path, how, _SH_DENYNO, may);
}

int __cdecl _sopen(const char *path, int how, int share, ...) {
    va_list more;
    int may;
    va_start(more, share);
    may = may_of(how, more);
    va_end(more);
    return open_it(path, how, share, may);
}

int __cdecl _creat(const char *path, int may) { return open_it(path, _O_CREAT | _O_TRUNC | _O_RDWR, _SH_DENYNO, may); }

int __cdecl _close(int file) {
    struct open_file *f = _lib_file(file);
    int error = 0;
    if (f == 0) return -1;
    if (f->handle != -1) error = _sys_close(f->handle);
    f->flags = 0;
    f->has_next = 0;
    return error == 0 ? 0 : _lib_no(error);
}

int __cdecl _dup(int file) {
    struct open_file *f = _lib_file(file);
    long handle;
    int error, number;
    if (f == 0) return -1;
    error = _sys_duplicate(f->handle, &handle);
    if (error != 0) return _lib_no(error);
    number = _lib_new_file(handle, f->flags);
    if (number < 0) _sys_close(handle);
    return number;
}

int __cdecl _dup2(int file, int as) {
    struct open_file *f = _lib_file(file);
    long handle;
    int error;
    if (f == 0) return -1;
    if (as < 0 || as >= MOST_FILES) {
        errno = EBADF;
        return -1;
    }
    if (file == as) return 0;
    error = _sys_duplicate(f->handle, &handle);
    if (error != 0) return _lib_no(error);
    if (_lib_files[as].flags & IS_OPEN) _close(as);
    _lib_files[as] = *f;
    _lib_files[as].handle = handle;
    return 0;
}

int __cdecl open(const char *path, int how, ...) {
    va_list more;
    int may;
    va_start(more, how);
    may = may_of(how, more);
    va_end(more);
    return open_it(path, how, _SH_DENYNO, may);
}

int __cdecl sopen(const char *path, int how, int share, ...) {
    va_list more;
    int may;
    va_start(more, share);
    may = may_of(how, more);
    va_end(more);
    return open_it(path, how, share, may);
}

int __cdecl creat(const char *path, int may) { return _creat(path, may); }
int __cdecl close(int file) { return _close(file); }
int __cdecl dup(int file) { return _dup(file); }
int __cdecl dup2(int file, int as) { return _dup2(file, as); }
int __cdecl umask(int may_not) { return _umask(may_not); }
