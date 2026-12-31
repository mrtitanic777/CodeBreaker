/* fabs: a number without its sign */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(fabs)
#endif

real __cdecl fabs(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("fabs"), x, 0, x);
    DROP_SIGN(b);
    return b.value;
}
