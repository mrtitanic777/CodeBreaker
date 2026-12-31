/* floor: the next whole number below */
#include "numbers.h"

real __cdecl floor(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("floor"), x, 0, x);
    if (IS_ENDLESS(b)) return _lib_wrong(_DOMAIN, NAME("floor"), x, 0, _lib_none());
    return _lib_x_down(x);
}
