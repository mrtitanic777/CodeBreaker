/* modf: the whole part of a number and the rest */
#include "numbers.h"

double __cdecl modf(double x, double *whole) {
    union bits b;
    b.value = x;
    if (IS_ENDLESS_OR_NONE(b)) {
        *whole = _lib_none();
        return _lib_wrong(_DOMAIN, "modf", x, 0, IS_NONE(b) ? x : _lib_none());
    }
    *whole = IS_NEGATIVE(b) ? _lib_x_up(x) : _lib_x_down(x);
    return x - *whole;
}
