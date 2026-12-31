/* log: the natural logarithm */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(log)
#endif

double __cdecl log(double x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, "log", x, 0, x);
    if (x == 0) return _lib_wrong(_SING, "log", x, 0, _lib_endless(1));
    if (x < 0) return _lib_wrong(_DOMAIN, "log", x, 0, _lib_none());
    return IS_ENDLESS(b) ? x : _lib_x_log(x);
}
