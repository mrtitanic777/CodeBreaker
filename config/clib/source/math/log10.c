/* log10: the logarithm to the base 10 */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(log10)
#endif

real __cdecl log10(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("log10"), x, 0, x);
    if (x == 0) return _lib_wrong(_SING, NAME("log10"), x, 0, _lib_endless(1));
    if (x < 0) return _lib_wrong(_DOMAIN, NAME("log10"), x, 0, _lib_none());
    return IS_ENDLESS(b) ? x : _lib_x_log10(x);
}
