/* _sys_open _sys_close _sys_read _sys_write _sys_seek _sys_cut _sys_flush _sys_duplicate _sys_lock_part _sys_standard _sys_make_standard _sys_kind: open files */
#include "int21.h"

/* Opens a file that is there. */
static int open(const char *path, int how, int share, unsigned *handle) {
    const unsigned access = how & SYS_WRITE ? how & SYS_READ ? 2 : 1 : 0;
    return _int21_at(0x3d00 | access | share | (how & SYS_NOT_INHERITED ? 0x80 : 0), 0, 0, path, handle);
}

int __cdecl _sys_open(const char *path, int how, int share, unsigned attributes, long *handle) {
    ADDRESSED unsigned made;
    int error;
    if (how & SYS_NEW) {
        error = _int21_at(0x5b00, 0, attributes, path, &made);
    } else {
        error = open(path, how, share, &made);
        if (error == 0 && (how & SYS_EMPTY)) {
            if (how & SYS_WRITE) {
                error = _sys_cut((long)made);
                if (error != 0) _sys_close((long)made);
            } else {                    /* (what is opened for reading alone cannot be cut) */
                _sys_close((long)made);
                error = open(path, SYS_WRITE, share, &made);
                if (error == 0) {
                    error = _sys_cut((long)made);
                    _sys_close((long)made);
                }
                if (error == 0) error = open(path, how, share, &made);
            }
        } else if (error == 2 && (how & SYS_CREATE)) {
            error = _int21_at(0x3c00, 0, attributes, path, &made);
        } else {
            attributes = 0;
        }
    }
    if (error == 0) *handle = (long)made;
    return error;
}

int __cdecl _sys_close(long handle) { return _int21_short(0x3e00, (unsigned)handle, 0, 0, 0); }

int __cdecl _sys_read(long handle, void *to, size_t count, size_t *done) {
    const int error = _int21_at(0x3f00, (unsigned)handle, count, to, done);
    if (error != 0) *done = 0;
    return error;
}

/* (to write nothing is to cut the file for DOS) */
int __cdecl _sys_write(long handle, const void *from, size_t count, size_t *done) {
    int error;
    *done = 0;
    if (count == 0) return 0;
    error = _int21_at(0x4000, (unsigned)handle, count, from, done);
    if (error != 0) *done = 0;
    return error;
}

static int seek(long handle, long distance, int from, long *place) {
    struct registers r = {0};
    int error;
    r.ax = 0x4200 | from;
    r.bx = (unsigned)handle;
    r.cx = (unsigned)((unsigned long)distance >> 16);
    r.dx = (unsigned)distance;
    error = _int21(&r);
    if (error == 0) *place = (long)((unsigned long)r.dx << 16 | r.ax);
    return error;
}

/* DOS goes before the beginning, too, and calls it no error. */
int __cdecl _sys_seek(long handle, long distance, int from, long *place) {
    ADDRESSED long before;
    int error;
    if (distance >= 0) return seek(handle, distance, from, place);
    error = seek(handle, 0, 1, &before);
    if (error == 0) error = seek(handle, distance, from, place);
    if (error == 0 && *place < 0) {
        seek(handle, before, 0, &before);
        error = 1;                                  /* EINVAL */
    }
    return error;
}

int __cdecl _sys_cut(long handle) { return _int21_short(0x4000, (unsigned)handle, 0, 0, 0); }

/* DOS has a function for it from 3.3 on; before, the end of a second handle does the same. */
int __cdecl _sys_flush(long handle) {
    ADDRESSED long second;
    int error = _int21_short(0x6800, (unsigned)handle, 0, 0, 0);
    if (error != 1) return error;
    error = _sys_duplicate(handle, &second);
    return error != 0 ? error : _sys_close(second);
}

int __cdecl _sys_duplicate(long handle, long *second) {
    ADDRESSED unsigned made;
    const int error = _int21_short(0x4500, (unsigned)handle, 0, 0, &made);
    if (error == 0) *second = (long)made;
    return error;
}

int __cdecl _sys_lock_part(long handle, long place, long length, int locked) {
    struct registers r = {0};
    r.ax = locked ? 0x5c00 : 0x5c01;
    r.bx = (unsigned)handle;
    r.cx = (unsigned)((unsigned long)place >> 16);
    r.dx = (unsigned)place;
    r.si = (unsigned)((unsigned long)length >> 16);
    r.di = (unsigned)length;
    return _int21(&r);
}

/* What a handle is (4400h): bit 7 for a device. */
static int information(long handle, unsigned *what) {
    struct registers r = {0};
    int error;
    r.ax = 0x4400;
    r.bx = (unsigned)handle;
    error = _int21(&r);
    *what = r.dx;
    return error;
}

long __cdecl _sys_standard(int number) {
    ADDRESSED unsigned what;
    return information(number, &what) == 0 ? (long)number : -1;
}

void __cdecl _sys_make_standard(int number, long handle) {
    if (handle != number) _int21_short(0x4600, (unsigned)handle, (unsigned)number, 0, 0);
}

int __cdecl _sys_kind(long handle) {
    ADDRESSED unsigned what;
    return information(handle, &what) == 0 && (what & 0x80) ? SYS_DEVICE : SYS_DISK;
}
