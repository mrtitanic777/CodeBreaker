/* sqrt: the square root */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(sqrt)
#endif

double __cdecl sqrt(double x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, "sqrt", x, 0, x);
    if (x < 0) return _lib_wrong(_DOMAIN, "sqrt", x, 0, _lib_none());
    return _lib_x_sqrt(x);
}
