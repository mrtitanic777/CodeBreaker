/* _int21 _int21_short _int21_at: DOS is called */
#include "int21.h"

int __cdecl _int21(struct registers __far *registers) {
    int error;
    __asm {
        push    ds
        push    si
        push    di
        les     di, registers
        mov     ax, es:[di]
        mov     bx, es:[di+2]
        mov     cx, es:[di+4]
        mov     dx, es:[di+6]
        mov     si, es:[di+8]
        push    es:[di+10]
        push    es:[di+14]
        mov     ds, es:[di+12]
        pop     es
        pop     di
        int     21h
        push    es
        push    di
        les     di, registers           ; (from here to sbb nothing changes the carry flag)
        mov     es:[di], ax
        mov     es:[di+2], bx
        mov     es:[di+4], cx
        mov     es:[di+6], dx
        mov     es:[di+8], si
        pop     es:[di+10]
        mov     es:[di+12], ds
        pop     es:[di+14]
        sbb     bx, bx
        and     ax, bx
        mov     error, ax
        pop     di
        pop     si
        pop     ds
    }
    return error;
}

int __cdecl _int21_at(unsigned ax, unsigned bx, unsigned cx, const void __far *at, unsigned *result) {
    struct registers r;
    int error;
    r.ax = ax;
    r.bx = bx;
    r.cx = cx;
    r.dx = OFFSET_OF(at);
    r.ds = SEGMENT_OF(at);
    r.es = r.ds;
    r.si = r.di = 0;
    error = _int21(&r);
    if (result != 0) *result = r.ax;
    return error;
}

int __cdecl _int21_short(unsigned ax, unsigned bx, unsigned cx, unsigned dx, unsigned *result) {
    static char here;
    return _int21_at(ax, bx, cx, FAR_POINTER(SEGMENT_OF(&here), dx), result);
}
