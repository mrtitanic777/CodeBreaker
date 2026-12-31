/* ceil: the next whole number above */
#include "numbers.h"

real __cdecl ceil(real x) {
    union bits b;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, NAME("ceil"), x, 0, x);
    if (IS_ENDLESS(b)) return _lib_wrong(_DOMAIN, NAME("ceil"), x, 0, _lib_none());
    return _lib_x_up(x);
}
