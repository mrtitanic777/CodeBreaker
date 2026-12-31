/* _sys_prepare_floating _sys_reset_floating _sys_end_floating: the coprocessor, or the emulator in its place */
#include <dos.h>
#include <stdlib.h>
#include "../system.h"

void __cdecl _emulator_begin(int is_there);
void __cdecl _emulator_end(void);

static int is_ready = 0;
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
static int is_there(void) {
    unsigned held = 0x5a5a;
    if (is_interrupt()) return 0;
    __asm fninit
    __asm fnstsw held
    if ((held & 0xff) != 0) return 0;
    __asm fnstcw held
    return (held & 0x103f) == 0x3f;
}

static void show(const char __far *text, unsigned count) {
    __asm {
        push ds
        mov ah, 40h
        mov bx, 1
        mov cx, count
        lds dx, text
        int 21h
        pop ds
    }
}

/* NO87=text in the environment, as Microsoft's libraries know it: no coprocessor is used, and the text is shown. */
static int is_unwanted(void) {
    const char __far *variable;
    unsigned __far *environment;
    unsigned count;
    _FP_SEG(environment) = _psp;
    _FP_OFF(environment) = 0x2C;
    _FP_SEG(variable) = *environment;
    _FP_OFF(variable) = 0;
    while (*variable != 0) {
        for (count = 0; variable[count] != 0; ++count) {}
        if (variable[0] == 'N' && variable[1] == 'O' && variable[2] == '8' && variable[3] == '7' && variable[4] == '=') {
            show(variable + 5, count - 5);
            show("\r\n", 2);
            return 1;
        }
        variable += count + 1;
    }
    return 0;
}

int __cdecl _sys_prepare_floating(void) {
    _emulator_begin(!is_unwanted() && is_there());
    is_ready = 1;
    _sys_reset_floating();
    return 0;
}

void __cdecl _sys_reset_floating(void) {
    __asm finit
    __asm fldcw begin
}

void __cdecl _sys_end_floating(void) {
    if (is_ready) _emulator_end();
    is_ready = 0;
}
