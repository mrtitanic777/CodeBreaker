/* tan: the tangent */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(tan)
#endif

real __cdecl tan(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("tan"), x, 0, x);
    if (IS_ENDLESS(b)) return _lib_wrong(_DOMAIN, NAME("tan"), x, 0, _lib_none());
    if (IS_LOST(b)) return _lib_wrong(_TLOSS, NAME("tan"), x, 0, _lib_none());
    return _lib_x_tan(x);
}
