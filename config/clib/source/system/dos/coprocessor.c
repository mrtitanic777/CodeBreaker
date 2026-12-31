/* _sys_prepare_floating _sys_reset_floating _sys_end_floating: the coprocessor */
#include "../system.h"

static const unsigned begin = 0x133f;                   /* all 64 bits */

/* Whether each floating instruction is to be an interrupt: bit EM of the machine's status, which a 286 and later have. (There a program can
   clear the upper four flags; before, they are always set.) */
static int is_interrupt(void) {
    unsigned status;
    __asm {
        xor ax, ax
        push ax
        popf
        pushf
        pop ax
        and ax, 0F000h
        cmp ax, 0F000h
        mov ax, 0
        je old
        _emit 0Fh                       ; smsw ax
        _emit 01h
        _emit 0E0h
    old:
        mov status, ax
        sti
    }
    return (int)(status & 4);
}

/* Without a coprocessor nothing is written by an instruction that is to write what it holds. */
int __cdecl _sys_prepare_floating(void) {
    unsigned held = 0x5a5a;
    if (is_interrupt()) return 1;
    __asm fninit
    __asm fnstsw held
    if ((held & 0xff) != 0) return 1;
    __asm fnstcw held
    if ((held & 0x103f) != 0x3f) return 1;
    _sys_reset_floating();
    return 0;
}

void __cdecl _sys_reset_floating(void) {
    __asm finit
    __asm fldcw begin
}

void __cdecl _sys_end_floating(void) {}
