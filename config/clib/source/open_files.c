/* _lib_files _lib_file _lib_new_file _lib_no _isatty _setmode _get_osfhandle _open_osfhandle isatty setmode: the table of open files */
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdlib.h>
#include "open_files.h"

struct open_file _lib_files[MOST_FILES];
static long lock;

static int kind_of(long handle) {
    const int kind = _sys_kind(handle);
    return kind == SYS_DEVICE ? IS_DEVICE : kind == SYS_PIPE ? IS_PIPE : 0;
}

/* The files a program begins with. */
static void prepare(void) {
    int i;
    for (i = 0; i < 5; ++i) {
        const long handle = _sys_standard(i);
        if (i > 2 && handle == -1) continue;
        _lib_files[i].handle = handle;
        _lib_files[i].flags = (unsigned char)(IS_OPEN | IS_TEXT | (handle == -1 ? IS_DEVICE : kind_of(handle)));
    }
}
#pragma data_seg(".CRT$XIC")
static function prepares = prepare;
#pragma data_seg()

struct open_file *__cdecl _lib_file(int number) {
    if (number >= 0 && number < MOST_FILES && (_lib_files[number].flags & IS_OPEN)) return &_lib_files[number];
    _doserrno = 0;
    errno = EBADF;
    return 0;
}

int __cdecl _lib_new_file(long handle, int flags) {
    int i;
    _sys_lock(&lock);
    for (i = 0; i < MOST_FILES && (_lib_files[i].flags & IS_OPEN); ++i) {}
    if (i < MOST_FILES) {
        _lib_files[i].handle = handle;
        _lib_files[i].has_next = 0;
        _lib_files[i].flags = (unsigned char)(flags | IS_OPEN);
    }
    _sys_unlock(&lock);
    if (i < MOST_FILES) return i;
    _doserrno = 0;
    errno = EMFILE;
    return -1;
}

int __cdecl _lib_no(int error) {
    _lib_failed(error);
    return -1;
}

int __cdecl _isatty(int file) { return file >= 0 && file < MOST_FILES ? _lib_files[file].flags & IS_DEVICE : 0; }

int __cdecl _setmode(int file, int mode) {
    struct open_file *f = _lib_file(file);
    int before;
    if (f == 0) return -1;
    if (mode != _O_TEXT && mode != _O_BINARY) {
        errno = EINVAL;
        return -1;
    }
    before = f->flags & IS_TEXT ? _O_TEXT : _O_BINARY;
    f->flags = (unsigned char)(mode == _O_TEXT ? f->flags | IS_TEXT : f->flags & ~IS_TEXT);
    return before;
}

long __cdecl _get_osfhandle(int file) {
    const struct open_file *f = _lib_file(file);
    return f == 0 ? -1 : f->handle;
}

int __cdecl _open_osfhandle(long handle, int how) {
    return _lib_new_file(handle, kind_of(handle) | (how & _O_APPEND ? APPENDS : 0) | (how & _O_TEXT ? IS_TEXT : 0));
}

int __cdecl isatty(int file) { return _isatty(file); }
int __cdecl setmode(int file, int mode) { return _setmode(file, mode); }
