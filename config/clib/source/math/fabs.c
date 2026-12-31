/* fabs: a number without its sign */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(fabs)
#endif

double __cdecl fabs(double x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, "fabs", x, 0, x);
    b.words[1] &= 0x7fffffffUL;
    return b.value;
}
