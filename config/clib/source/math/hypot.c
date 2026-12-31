/* _hypot _cabs: the longest side of a triangle with a right angle */
#include "numbers.h"

real __cdecl _hypot(real x, real y) {
    union bits a, b;
    real result;
    a.value = x;
    b.value = y;
    if (IS_ENDLESS(a) || IS_ENDLESS(b)) return _lib_endless(0);
    if (IS_NONE(a) || IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("_hypot"), x, y, IS_NONE(a) ? x : y);
    DROP_SIGN(a);
    DROP_SIGN(b);
    if (a.value == 0 || b.value == 0) return a.value + b.value;
#ifndef LONG_NUMBERS
    result = _lib_x_third_side(a.value, b.value);
#else
    {
        /* (the squares must have room) */
        const int by = (EXPONENT(a) > EXPONENT(b) ? EXPONENT(a) : EXPONENT(b)) - EXPONENT_OF_A_HALF;
        result = _lib_x_scale(_lib_x_third_side(_lib_x_scale(a.value, -by), _lib_x_scale(b.value, -by)), by);
    }
#endif
    return _lib_checked(NAME("_hypot"), x, y, result);
}

real __cdecl _cabs(struct _complex z) { return _hypot(z.x, z.y); }
