/* _lib_tanh _CItanh: the hyperbolic tangent */
#include "numbers.h"

real __cdecl _lib_tanh(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("tanh"), x, 0, x);
    if (x == 0) return x;
    if (x > 40) return 1;               /* (nearer to it than any other number) */
    if (x < -40) return -1;
    return _lib_x_tanh(x);
}

#ifdef _M_IX86
/* For the compiler, which has the argument in the processor for numbers. */
__declspec(naked) void __cdecl _CItanh(void) {
    __asm {
        sub esp, 8
        fstp qword ptr [esp]
        call _lib_tanh
        add esp, 8
        ret
    }
}
#endif
