/* cos: the cosine */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(cos)
#endif

double __cdecl cos(double x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, "cos", x, 0, x);
    if (IS_ENDLESS(b)) return _lib_wrong(_DOMAIN, "cos", x, 0, _lib_none());
    if ((b.words[1] & 0x7ff00000UL) >= LOST) return _lib_wrong(_TLOSS, "cos", x, 0, _lib_none());
    return _lib_x_cos(x);
}
