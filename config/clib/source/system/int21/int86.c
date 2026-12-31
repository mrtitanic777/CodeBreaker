/* _int86 _int86x _intdos _intdosx _bdos _segread _dosexterr: interrupts with the registers of dos.h */
#include <dos.h>
#include "int21.h"

int __cdecl _int21_interrupt(int number, struct registers __far *registers);

static int call(int number, const union _REGS *in, union _REGS *out, struct _SREGS *segments) {
    static char here;
    struct registers r;
    r.ax = in->x.ax;
    r.bx = in->x.bx;
    r.cx = in->x.cx;
    r.dx = in->x.dx;
    r.si = in->x.si;
    r.di = in->x.di;
    r.ds = segments != 0 ? segments->ds : SEGMENT_OF(&here);
    r.es = segments != 0 ? segments->es : SEGMENT_OF(&here);
    out->x.cflag = _int21_interrupt(number, &r);
    if (out->x.cflag != 0) _lib_failed(r.ax);
    out->x.ax = r.ax;
    out->x.bx = r.bx;
    out->x.cx = r.cx;
    out->x.dx = r.dx;
    out->x.si = r.si;
    out->x.di = r.di;
    if (segments != 0) {
        segments->ds = r.ds;
        segments->es = r.es;
    }
    return r.ax;
}

int __cdecl _int86(int number, union _REGS *in, union _REGS *out) { return call(number, in, out, 0); }
int __cdecl _int86x(int number, union _REGS *in, union _REGS *out, struct _SREGS *segments) { return call(number, in, out, segments); }
int __cdecl _intdos(union _REGS *in, union _REGS *out) { return call(0x21, in, out, 0); }
int __cdecl _intdosx(union _REGS *in, union _REGS *out, struct _SREGS *segments) { return call(0x21, in, out, segments); }

int __cdecl _bdos(int function, unsigned int dx, unsigned int al) {
    static char here;
    struct registers r = {0};
    r.ax = (unsigned)function << 8 | (al & 0xff);
    r.dx = dx;
    r.ds = r.es = SEGMENT_OF(&here);
    _int21(&r);
    return r.ax;
}

void __cdecl _segread(struct _SREGS *segments) {
    unsigned e, c, s, d;
    __asm {
        mov e, es
        mov c, cs
        mov s, ss
        mov d, ds
    }
    segments->es = e;
    segments->cs = c;
    segments->ss = s;
    segments->ds = d;
}

/* What DOS has to say of the last error, from version 3 on. */
int __cdecl _dosexterr(struct _DOSERROR *error) {
    struct registers r = {0};
    r.ax = 0x5900;
    _int21(&r);
    if (error != 0) {
        error->exterror = r.ax;
        error->errclass = (char)(r.bx >> 8);
        error->action = (char)r.bx;
        error->locus = (char)(r.cx >> 8);
    }
    return r.ax;
}
