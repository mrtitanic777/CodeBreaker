/* _lib_cosh _CIcosh: the hyperbolic cosine */
#include "numbers.h"

real __cdecl _lib_cosh(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("cosh"), x, 0, x);
    if (IS_ENDLESS(b)) return _lib_endless(0);
    b.value = _lib_x_cosh(x);
    return IS_ENDLESS(b) ? _lib_wrong(_OVERFLOW, NAME("cosh"), x, 0, b.value) : b.value;
}

#ifdef _M_IX86
/* For the compiler, which has the argument in the processor for numbers. */
__declspec(naked) void __cdecl _CIcosh(void) {
    __asm {
        sub esp, 8
        fstp qword ptr [esp]
        call _lib_cosh
        add esp, 8
        ret
    }
}
#endif
