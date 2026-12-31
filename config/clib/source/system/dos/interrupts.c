/* _sys_on_break _sys_on_fault: what interrupts a program */
#include <signal.h>
#include <stdlib.h>
#include "../int21/int21.h"

typedef void (__interrupt __far *vector)(void);
static int (__cdecl *on_break)(int signal);
static vector before;

static void set(vector to) { _int21_at(0x2523, 0, 0, (const void __far *)to, 0); }

/* DOS calls this for ^C, with nothing of its own at work. */
static void __interrupt __far pressed(void) {
    __asm sti
    if (!(*on_break)(SIGINT)) _exit(3);
}

int __cdecl _sys_on_break(int (__cdecl *asked)(int signal)) {
    if (asked != 0 && on_break == 0) {
        struct registers r = {0};
        r.ax = 0x3523;
        _int21(&r);
        before = (vector)FAR_POINTER(r.es, r.bx);
        set(pressed);
    } else if (asked == 0 && on_break != 0) {
        set(before);
    }
    on_break = asked;
    return 0;
}

/* (the processor of that time has no protection, and says nothing of what a number was wrong in) */
void __cdecl _sys_on_fault(int (__cdecl *asked)(int signal, int code)) { (void)asked; }
