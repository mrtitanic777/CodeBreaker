/* ldexp: a number times a power of 2 */
#include "numbers.h"

real __cdecl ldexp(real x, int exponent) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("ldexp"), x, exponent, x);
    if (IS_ENDLESS(b) || x == 0) return x;
    return _lib_checked(NAME("ldexp"), x, exponent, _lib_x_scale(x, exponent));
}
