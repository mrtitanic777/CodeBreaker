/* _inp _inpw _outp _outpw: the processor's ports */
#include <conio.h>

#ifdef _MSC_VER
#pragma function(_inp, _inpw, _outp, _outpw)
#endif

int __cdecl _inp(unsigned port) {
    int result;
    __asm {
        mov     dx, port
        in      al, dx
        xor     ah, ah
        mov     result, ax
    }
    return result;
}

unsigned __cdecl _inpw(unsigned port) {
    unsigned result;
    __asm {
        mov     dx, port
        in      ax, dx
        mov     result, ax
    }
    return result;
}

int __cdecl _outp(unsigned port, int value) {
    __asm {
        mov     dx, port
        mov     ax, value
        out     dx, al
    }
    return value;
}

unsigned __cdecl _outpw(unsigned port, unsigned value) {
    __asm {
        mov     dx, port
        mov     ax, value
        out     dx, ax
    }
    return value;
}
