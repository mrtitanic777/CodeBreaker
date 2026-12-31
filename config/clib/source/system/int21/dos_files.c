/* _dos_open _dos_creat _dos_creatnew _dos_close _dos_commit _dos_read _dos_write _dos_seek _dos_lock _dos_getftime _dos_setftime: files as DOS itself has them */
#include <dos.h>
#include "int21.h"

/* DOS's error, which errno gets, too. */
static unsigned said(int error) {
    if (error != 0) _lib_failed(error);
    return (unsigned)error;
}

/* (with an error `file` stays as it was) */
static unsigned with_file(unsigned ax, unsigned cx, const char *path, int *file) {
    ADDRESSED unsigned made;
    const int error = _int21_at(ax, 0, cx, path, &made);
    if (error == 0) *file = (int)made;
    return said(error);
}
unsigned __cdecl _dos_open(const char *path, unsigned how, int *file) { return with_file(0x3d00 | (how & 0xff), 0, path, file); }
unsigned __cdecl _dos_creat(const char *path, unsigned attributes, int *file) { return with_file(0x3c00, attributes, path, file); }
unsigned __cdecl _dos_creatnew(const char *path, unsigned attributes, int *file) { return with_file(0x5b00, attributes, path, file); }

unsigned __cdecl _dos_close(int file) { return said(_int21_short(0x3e00, (unsigned)file, 0, 0, 0)); }
unsigned __cdecl _dos_commit(int file) { return said(_int21_short(0x6800, (unsigned)file, 0, 0, 0)); }

static unsigned with_count(unsigned ax, int file, const void __far *at, unsigned count, unsigned *done) {
    ADDRESSED unsigned moved;
    const int error = _int21_at(ax, (unsigned)file, count, at, &moved);
    if (error == 0) *done = moved;
    return said(error);
}
unsigned __cdecl _dos_read(int file, void __far *to, unsigned count, unsigned *done) { return with_count(0x3f00, file, to, count, done); }
unsigned __cdecl _dos_write(int file, const void __far *from, unsigned count, unsigned *done) { return with_count(0x4000, file, from, count, done); }

/* The place; with an error the upper half is 0 and the lower one is DOS's number. */
unsigned long __cdecl _dos_seek(int file, unsigned long distance, int from) {
    struct registers r = {0};
    r.ax = 0x4200 | (from & 0xff);
    r.bx = (unsigned)file;
    r.cx = (unsigned)(distance >> 16);
    r.dx = (unsigned)distance;
    if (said(_int21(&r)) != 0) r.dx = 0;
    return (unsigned long)r.dx << 16 | r.ax;
}

unsigned __cdecl _dos_lock(int file, int is_unlocked, unsigned long place, unsigned long length) { return said(_sys_lock_part(file, (long)place, (long)length, !is_unlocked)); }

unsigned __cdecl _dos_getftime(int file, unsigned *date, unsigned *time) {
    struct registers r = {0};
    int error;
    r.ax = 0x5700;
    r.bx = (unsigned)file;
    error = _int21(&r);
    if (error == 0) {
        *date = r.dx;
        *time = r.cx;
    }
    return said(error);
}
unsigned __cdecl _dos_setftime(int file, unsigned date, unsigned time) { return said(_int21_short(0x5701, (unsigned)file, time, date, 0)); }
