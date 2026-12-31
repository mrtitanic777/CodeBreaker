/* _inp _inpw _inpd _outp _outpw _outpd: the processor's ports, which Windows NT gives to no program */
#include <conio.h>

#ifdef _MSC_VER
#pragma function(_inp, _inpw, _inpd, _outp, _outpw, _outpd)
#endif

int __cdecl _inp(unsigned short port) {
    int result;
    __asm {
        mov     dx, port
        xor     eax, eax
        in      al, dx
        mov     result, eax
    }
    return result;
}

unsigned short __cdecl _inpw(unsigned short port) {
    unsigned short result;
    __asm {
        mov     dx, port
        in      ax, dx
        mov     result, ax
    }
    return result;
}

unsigned long __cdecl _inpd(unsigned short port) {
    unsigned long result;
    __asm {
        mov     dx, port
        in      eax, dx
        mov     result, eax
    }
    return result;
}

int __cdecl _outp(unsigned short port, int value) {
    __asm {
        mov     dx, port
        mov     eax, value
        out     dx, al
    }
    return value;
}

unsigned short __cdecl _outpw(unsigned short port, unsigned short value) {
    __asm {
        mov     dx, port
        mov     ax, value
        out     dx, ax
    }
    return value;
}

unsigned long __cdecl _outpd(unsigned short port, unsigned long value) {
    __asm {
        mov     dx, port
        mov     eax, value
        out     dx, eax
    }
    return value;
}
