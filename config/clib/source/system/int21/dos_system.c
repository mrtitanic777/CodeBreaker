/* _dos_getdrive _dos_setdrive _dos_getdiskfree _dos_getdate _dos_setdate _dos_gettime _dos_settime: drives and the clock, as DOS itself has them */
#include <errno.h>
#include <stdlib.h>
#include <dos.h>
#include "int21.h"

void __cdecl _dos_getdrive(unsigned *drive) { *drive = (unsigned)_sys_drive(); }

void __cdecl _dos_setdrive(unsigned drive, unsigned *count) {
    ADDRESSED unsigned ax;
    _int21_short(0x0e00, 0, 0, drive - 1, &ax);
    *count = ax & 0xff;
}

/* (DOS has no number for this error, only -1) */
unsigned __cdecl _dos_getdiskfree(unsigned drive, struct _diskfree_t *space) {
    struct registers r = {0};
    r.ax = 0x3600;
    r.dx = drive;
    _int21(&r);
    if (r.ax == 0xffff) {
        errno = EINVAL;
        return 1;
    }
    space->sectors_per_cluster = r.ax;
    space->avail_clusters = r.bx;
    space->bytes_per_sector = r.cx;
    space->total_clusters = r.dx;
    return 0;
}

/* DOS says of a wrong date or time that al is not 0. */
static unsigned set(unsigned ax, unsigned cx, unsigned dx) {
    struct registers r = {0};
    r.ax = ax;
    r.cx = cx;
    r.dx = dx;
    _int21(&r);
    if ((r.ax & 0xff) == 0) return 0;
    errno = EINVAL;
    return r.ax & 0xff;
}

void __cdecl _dos_getdate(struct _dosdate_t *date) {
    struct registers r = {0};
    r.ax = 0x2a00;
    _int21(&r);
    date->year = r.cx;
    date->month = (unsigned char)(r.dx >> 8);
    date->day = (unsigned char)r.dx;
    date->dayofweek = (unsigned char)r.ax;
}
unsigned __cdecl _dos_setdate(struct _dosdate_t *date) { return set(0x2b00, date->year, (unsigned)date->month << 8 | date->day); }

void __cdecl _dos_gettime(struct _dostime_t *time) {
    struct registers r = {0};
    r.ax = 0x2c00;
    _int21(&r);
    time->hour = (unsigned char)(r.cx >> 8);
    time->minute = (unsigned char)r.cx;
    time->second = (unsigned char)(r.dx >> 8);
    time->hsecond = (unsigned char)r.dx;
}
unsigned __cdecl _dos_settime(struct _dostime_t *time) { return set(0x2d00, (unsigned)time->hour << 8 | time->minute, (unsigned)time->second << 8 | time->hsecond); }
