/* frexp: a number as one from 0.5 to 1 times a power of 2 */
#include "numbers.h"

double __cdecl frexp(double x, int *exponent) {
    union bits b;
    b.value = x;
    if (IS_ENDLESS_OR_NONE(b)) {
        *exponent = -1;
        return _lib_wrong(_DOMAIN, "frexp", x, 0, IS_NONE(b) ? x : _lib_none());
    }
    *exponent = 0;
    if (x == 0) return 0;
    if ((b.words[1] & 0x7ff00000UL) == 0) {                     /* (such a small number has fewer bits) */
        b.value = x * 18014398509481984.0;                      /* 2 to the 54th */
        *exponent = -54;
    }
    *exponent += (int)(b.words[1] >> 20 & 0x7ff) - 1022;
    b.words[1] = (b.words[1] & 0x800fffffUL) | 0x3fe00000UL;
    return b.value;
}
