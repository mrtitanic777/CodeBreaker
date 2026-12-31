/* _lib_acos _CIacos: the angle with this cosine */
#include "numbers.h"

real __cdecl _lib_acos(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("acos"), x, 0, x);
    if (x < -1 || x > 1) return _lib_wrong(_DOMAIN, NAME("acos"), x, 0, _lib_none());
    return _lib_x_acos(x);
}

#ifdef _M_IX86
/* For the compiler, which has the argument in the processor for numbers. */
__declspec(naked) void __cdecl _CIacos(void) {
    __asm {
        sub esp, 8
        fstp qword ptr [esp]
        call _lib_acos
        add esp, 8
        ret
    }
}
#endif
