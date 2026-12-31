/* sin: the sine */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(sin)
#endif

real __cdecl sin(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("sin"), x, 0, x);
    if (IS_ENDLESS(b)) return _lib_wrong(_DOMAIN, NAME("sin"), x, 0, _lib_none());
    if (IS_LOST(b)) return _lib_wrong(_TLOSS, NAME("sin"), x, 0, _lib_none());
    return _lib_x_sin(x);
}
