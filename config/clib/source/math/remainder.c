/* _lib_fmod _CIfmod: what a division leaves, with the sign of x */
#include "numbers.h"

double __cdecl _lib_fmod(double x, double y) {
    union bits a, b;
    a.value = x;
    b.value = y;
    if (IS_NONE(a) || IS_NONE(b) || IS_ENDLESS(a) || IS_ENDLESS(b) || y == 0) return _lib_wrong(_DOMAIN, "fmod", x, y, _lib_none());
    return _lib_x_fmod(x, y);
}

#ifdef _M_IX86
/* For the compiler, which has the arguments in the processor for numbers. */
__declspec(naked) void __cdecl _CIfmod(void) {
    __asm {
        sub esp, 16
        fstp qword ptr [esp + 8]
        fstp qword ptr [esp]
        call _lib_fmod
        add esp, 16
        ret
    }
}
#endif
