/* atan2: the angle of a point */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(atan2)
#endif

real __cdecl atan2(real y, real x) {
    union bits a, b;
    a.value = y;
    b.value = x;
    if (IS_NONE(a) || IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("atan2"), y, x, _lib_none());
    if ((IS_ENDLESS(a) && IS_ENDLESS(b)) || (y == 0 && x == 0)) return _lib_wrong(_DOMAIN, NAME("atan2"), y, x, _lib_none());
    return _lib_x_atan2(y, x);
}
