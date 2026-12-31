/* _lib_sinh _CIsinh: the hyperbolic sine */
#include "numbers.h"

real __cdecl _lib_sinh(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("sinh"), x, 0, x);
    if (IS_ENDLESS(b) || x == 0) return x;
    b.value = _lib_x_sinh(x);
    return IS_ENDLESS(b) ? _lib_wrong(_OVERFLOW, NAME("sinh"), x, 0, b.value) : b.value;
}

#ifdef _M_IX86
/* For the compiler, which has the argument in the processor for numbers. */
__declspec(naked) void __cdecl _CIsinh(void) {
    __asm {
        sub esp, 8
        fstp qword ptr [esp]
        call _lib_sinh
        add esp, 8
        ret
    }
}
#endif
