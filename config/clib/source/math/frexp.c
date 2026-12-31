/* frexp: a number as one from 0.5 to 1 times a power of 2 */
#include "numbers.h"

real __cdecl frexp(real x, int *exponent) {
    union bits b;
    b.value = x;
    if (IS_ENDLESS_OR_NONE(b)) {
        *exponent = -1;
        return _lib_wrong(_DOMAIN, NAME("frexp"), x, 0, IS_NONE(b) ? x : _lib_none());
    }
    *exponent = 0;
    if (x == 0) return 0;
    if (EXPONENT(b) == 0) {                     /* (such a small number has fewer bits) */
        b.value = x * 18446744073709551616.0;   /* 2 to the 64th */
        *exponent = -64;
    }
    *exponent += EXPONENT(b) - EXPONENT_OF_A_HALF;
    MAKE_A_HALF(b);
    return b.value;
}
