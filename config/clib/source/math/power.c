/* _lib_pow _CIpow: x to the power of y */
#include "numbers.h"

real __cdecl _lib_pow(real x, real y) {
    union bits a, b, r;
    const int kind = (a.value = x, b.value = y, IS_ENDLESS_OR_NONE(b)) ? 2 : _lib_whole_kind(y);
    const int is_negative = IS_NEGATIVE(a) && kind == 1;                /* the result, that is */
    if (IS_NONE(a) || IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("pow"), x, y, _lib_none());
#ifdef _LIB_16
    if (x == 0 && y == 0) return _lib_wrong(_DOMAIN, NAME("pow"), x, y, 0);
#endif
    if (y == 0) return 1;
    if (IS_ENDLESS(b)) {
        const real size = x < 0 ? -x : x;
        if (size == 1) return _lib_wrong(_DOMAIN, NAME("pow"), x, y, _lib_none());
        return (size > 1) == (y > 0) ? _lib_endless(0) : 0;
    }
    if (x == 0) return y > 0 ? _lib_nothing(is_negative) : _lib_wrong(_SING, NAME("pow"), x, y, _lib_endless(is_negative));
    if (IS_ENDLESS(a)) return y > 0 ? _lib_endless(is_negative) : _lib_nothing(is_negative);
    if (x < 0 && kind == 0) return _lib_wrong(_DOMAIN, NAME("pow"), x, y, _lib_none());
    r.value = _lib_x_pow(x < 0 ? -x : x, y);
    if (is_negative) SET_SIGN(r);
    return _lib_checked(NAME("pow"), x, y, r.value);
}

#ifdef _M_IX86
/* For the compiler, which has the arguments in the processor for numbers. */
__declspec(naked) void __cdecl _CIpow(void) {
    __asm {
        sub esp, 16
        fstp qword ptr [esp + 8]
        fstp qword ptr [esp]
        call _lib_pow
        add esp, 16
        ret
    }
}
#endif
