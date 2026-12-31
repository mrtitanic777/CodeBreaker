/* _finite _isnan _fpclass _copysign _chgsign: a number by its bits */
#include <float.h>
#include "numbers.h"

int __cdecl _finite(double x) {
    union bits b;
    b.value = x;
    return !IS_ENDLESS_OR_NONE(b);
}

int __cdecl _isnan(double x) {
    union bits b;
    b.value = x;
    return IS_NONE(b);
}

int __cdecl _fpclass(double x) {
    union bits b;
    int is_negative;
    b.value = x;
    if (IS_NONE(b)) return b.words[1] & 0x80000UL ? _FPCLASS_QNAN : _FPCLASS_SNAN;
    is_negative = IS_NEGATIVE(b);
    if (IS_ENDLESS(b)) return is_negative ? _FPCLASS_NINF : _FPCLASS_PINF;
    if (EXPONENT(b) != 0) return is_negative ? _FPCLASS_NN : _FPCLASS_PN;
    DROP_SIGN(b);
    if ((b.words[1] | b.words[0]) == 0) return is_negative ? _FPCLASS_NZ : _FPCLASS_PZ;
    return is_negative ? _FPCLASS_ND : _FPCLASS_PD;
}

double __cdecl _copysign(double x, double sign) {
    union bits b, s;
    b.value = x;
    s.value = sign;
    DROP_SIGN(b);
    if (IS_NEGATIVE(s)) SET_SIGN(b);
    return b.value;
}

double __cdecl _chgsign(double x) {
    union bits b;
    b.value = x;
    b.words[1] ^= 0x80000000UL;
    return b.value;
}
