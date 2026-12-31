/* atan: the angle with this tangent */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(atan)
#endif

real __cdecl atan(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("atan"), x, 0, x);
    return _lib_x_atan2(x, 1.0);
}
