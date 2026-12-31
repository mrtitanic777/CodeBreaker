/* _sys_prepare_floating _sys_reset_floating _sys_end_floating: the coprocessor, which Windows keeps ready */
#include "../system.h"

static const unsigned short begin = 0x27f;              /* 53 bits */

int __cdecl _sys_prepare_floating(void) { return 0; }

void __cdecl _sys_reset_floating(void) {
    __asm fninit
    __asm fldcw begin
}

void __cdecl _sys_end_floating(void) {}
