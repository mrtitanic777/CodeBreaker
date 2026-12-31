/* _logb _scalb _nextafter: a number's exponent, its product with a power of 2, and the numbers beside it */
#include <float.h>
#include "numbers.h"

double __cdecl _logb(double x) {
    union bits b;
    int exponent;
    b.value = x;
    if (IS_ENDLESS_OR_NONE(b)) return x;
    if (x == 0) return _lib_wrong(_SING, "_logb", x, 0, _lib_endless(1));
    exponent = EXPONENT(b);
    if (exponent != 0) return exponent - 1023;
    DROP_SIGN(b);
    for (exponent = -1022; (b.words[1] & 0x100000UL) == 0; --exponent) {
        b.words[1] = b.words[1] << 1 | b.words[0] >> 31;
        b.words[0] <<= 1;
    }
    return exponent;
}

double __cdecl _scalb(double x, long exponent) {
    union bits b;
    b.value = x;
    if (IS_ENDLESS_OR_NONE(b) || x == 0) return x;
    /* (no double goes further than 2098) */
    return _lib_x_scale(x, exponent > 2200 ? 2200 : exponent < -2200 ? -2200 : (int)exponent);
}

/* The next one from x to y. */
double __cdecl _nextafter(double x, double y) {
    union bits b, to;
    b.value = x;
    to.value = y;
    if (IS_NONE(b)) return x;
    if (IS_NONE(to)) return y;
    if (x == y) return x;
    if (x == 0) {
        b.words[0] = 1;
        b.words[1] = y < 0 ? 0x80000000UL : 0;
    } else if ((y > x) == (x > 0)) {
        if (++b.words[0] == 0) ++b.words[1];
    } else {
        if (b.words[0]-- == 0) --b.words[1];
    }
    return b.value;
}
