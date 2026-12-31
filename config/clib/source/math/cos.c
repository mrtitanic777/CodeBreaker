/* cos: the cosine */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(cos)
#endif

real __cdecl cos(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("cos"), x, 0, x);
    if (IS_ENDLESS(b)) return _lib_wrong(_DOMAIN, NAME("cos"), x, 0, _lib_none());
    if (IS_LOST(b)) return _lib_wrong(_TLOSS, NAME("cos"), x, 0, _lib_none());
    return _lib_x_cos(x);
}
