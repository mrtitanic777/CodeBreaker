/* _sys_prepare_floating _sys_reset_floating _sys_end_floating: the coprocessor, which Windows keeps ready */
#include "../system.h"

int __cdecl _sys_prepare_floating(void) { return 0; }

/* (64 bits, as with 2.0; a program begins with the 53 of Windows) */
void __cdecl _sys_reset_floating(void) { __asm fninit }

void __cdecl _sys_end_floating(void) {}
