/* tan: the tangent */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(tan)
#endif

double __cdecl tan(double x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, "tan", x, 0, x);
    if (IS_ENDLESS(b)) return _lib_wrong(_DOMAIN, "tan", x, 0, _lib_none());
    if ((b.words[1] & 0x7ff00000UL) >= 0x43e00000UL) return _lib_wrong(_TLOSS, "tan", x, 0, _lib_none());     /* 2 to the 63rd */
    return _lib_x_tan(x);
}
