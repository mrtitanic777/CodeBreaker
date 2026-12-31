/* _bios_equiplist _bios_memsize _bios_timeofday _bios_keybrd _bios_printer _bios_serialcom _bios_disk: the BIOS */
#include <bios.h>

unsigned __cdecl _bios_equiplist(void) {
    unsigned result;
    __asm int 11h
    __asm mov result, ax
    return result;
}

unsigned __cdecl _bios_memsize(void) {
    unsigned result;
    __asm int 12h
    __asm mov result, ax
    return result;
}

unsigned __cdecl _bios_timeofday(unsigned service, long *ticks) {
    unsigned upper = (unsigned)(*ticks >> 16), lower = (unsigned)*ticks, result;
    __asm {
        mov     ah, byte ptr service
        mov     cx, upper
        mov     dx, lower
        int     1ah
        mov     upper, cx
        mov     lower, dx
        mov     result, ax
    }
    if (service == _TIME_GETCLOCK) *ticks = (long)((unsigned long)upper << 16 | lower);
    return service == _TIME_GETCLOCK ? result & 0xff : result;
}

/* (whether a key waits is said by the zero flag) */
unsigned __cdecl _bios_keybrd(unsigned service) {
    unsigned result;
    __asm {
        mov     ah, byte ptr service
        int     16h
        mov     bx, 0
        jz      asked
        inc     bx
    asked:
        mov     cx, service
        and     cl, 0fh
        cmp     cl, 1
        jne     done
        or      bx, bx
        jnz     done
        xor     ax, ax
    done:
        mov     result, ax
    }
    return (service & 0x0f) == _KEYBRD_SHIFTSTATUS && service == _KEYBRD_SHIFTSTATUS ? result & 0xff : result;
}

unsigned __cdecl _bios_printer(unsigned service, unsigned printer, unsigned data) {
    unsigned result;
    __asm {
        mov     ah, byte ptr service
        mov     al, byte ptr data
        mov     dx, printer
        int     17h
        mov     result, ax
    }
    return result >> 8;
}

unsigned __cdecl _bios_serialcom(unsigned service, unsigned port, unsigned data) {
    unsigned result;
    __asm {
        mov     ah, byte ptr service
        mov     al, byte ptr data
        mov     dx, port
        int     14h
        mov     result, ax
    }
    return result;
}

/* A track has ten bits: the upper two go with the sector. */
unsigned __cdecl _bios_disk(unsigned service, struct _diskinfo_t *what) {
    const unsigned place = what->track << 8 | (what->track >> 2 & 0xc0) | (what->sector & 0x3f), head = what->head << 8 | (what->drive & 0xff);
    const unsigned function = service << 8 | (what->nsectors & 0xff);
    void __far *const buffer = what->buffer;
    unsigned result;
    __asm {
        push    es
        mov     ax, function
        mov     cx, place
        mov     dx, head
        les     bx, buffer
        int     13h
        mov     result, ax
        pop     es
    }
    return result;
}
