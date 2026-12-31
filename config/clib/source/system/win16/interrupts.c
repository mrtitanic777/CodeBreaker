/* _sys_on_break _sys_on_fault: a window program has no ^C, and its faults are Windows' */
#include "win16.h"

int __cdecl _sys_on_break(int (__cdecl *asked)(int signal)) {
    (void)asked;
    return 0;
}

void __cdecl _sys_on_fault(int (__cdecl *asked)(int signal, int code)) { (void)asked; }
