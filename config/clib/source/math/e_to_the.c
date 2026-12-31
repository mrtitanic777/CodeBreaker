/* _lib_exp _CIexp: e to the power of x */
#include "numbers.h"

real __cdecl _lib_exp(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("exp"), x, 0, x);
    if (IS_ENDLESS(b)) return IS_NEGATIVE(b) ? 0 : x;
    return _lib_checked(NAME("exp"), x, 0, _lib_x_exp(x));
}

#ifdef _M_IX86
/* For the compiler, which has the argument in the processor for numbers. */
__declspec(naked) void __cdecl _CIexp(void) {
    __asm {
        sub esp, 8
        fstp qword ptr [esp]
        call _lib_exp
        add esp, 8
        ret
    }
}
#endif
