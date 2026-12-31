/* _sys_prepare_floating _sys_reset_floating _sys_end_floating: the coprocessor by way of WIN87EM, which computes itself where there is none

   Windows changes each floating instruction for that while it loads the program, if the linker marked it. It marks those that wait for the
   coprocessor (fstcw, not fnstcw): so there are no others in this library. */
#include "../system.h"

static const unsigned begin = 0x133f;                   /* all 64 bits */
static int is_ready = 0;

/* BX says what is to be done: 0 begin, 1 as at the beginning, 2 end, 3 DX:AX is the function for errors. With the carry flag it did not go. */
void __far __cdecl _fpMath(void);

static int ask(int what, unsigned long with) {
    int failed;
    __asm {
        push ds
        push si
        push di
        mov bx, what
        mov ax, word ptr with
        mov dx, word ptr with+2
        call far ptr _fpMath
        sbb ax, ax
        pop di
        pop si
        pop ds
        mov failed, ax
    }
    return failed;
}

/* It tells of some errors though all are masked. The result is made already: the program goes on. */
static void __far __cdecl go_on(void) {}

int __cdecl _sys_prepare_floating(void) {
    if (ask(0, 0x9876)) return 1;
    ask(3, (unsigned long)(void __far *)go_on);
    is_ready = 1;
    _sys_reset_floating();
    return 0;
}

void __cdecl _sys_reset_floating(void) {
    ask(1, 0);
    __asm fldcw begin
}

void __cdecl _sys_end_floating(void) {
    if (is_ready) ask(2, 0);
    is_ready = 0;
}
