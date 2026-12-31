/* _dos_allocmem _dos_freemem _dos_setblock _dos_keep: DOS's memory */
#include <dos.h>
#include "../int21/int21.h"

static unsigned said(int error) {
    if (error != 0) _lib_failed(error);
    return (unsigned)error;
}

unsigned __cdecl _dos_allocmem(unsigned size, unsigned *segment) {
    struct registers r = {0};
    int error;
    r.ax = 0x4800;
    r.bx = size;
    error = _int21(&r);
    *segment = error == 0 ? r.ax : r.bx;
    return said(error);
}

unsigned __cdecl _dos_freemem(unsigned segment) {
    struct registers r = {0};
    r.ax = 0x4900;
    r.es = segment;
    return said(_int21(&r));
}

unsigned __cdecl _dos_setblock(unsigned size, unsigned segment, unsigned *most) {
    struct registers r = {0};
    int error;
    r.ax = 0x4a00;
    r.bx = size;
    r.es = segment;
    error = _int21(&r);
    if (error != 0) *most = r.bx;
    return said(error);
}

/* (what stays is only right if no file is open and no function waits for the end) */
void __cdecl _dos_keep(unsigned code, unsigned size) {
    _lib_end_last();
    _int21_short(0x3100 | (code & 0xff), 0, 0, size, 0);
}
