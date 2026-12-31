/* _lib_second_kind: the Bessel functions of the second kind, of any order */
#include "bessel.h"

real __cdecl _lib_second_kind(char *name, int n, real x) {
    union bits b;
    int is_negative = 0, k;
    ADDRESSED struct both_kinds all;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, name, x, 0, x);
    if (n < 0) {
        n = -n;
        is_negative = n % 2;
    }
    if (x < 0) return _lib_wrong(_DOMAIN, name, x, 0, _lib_none());
#ifdef _LIB_16                          /* (in 32 bits it was no error) */
    if (x == 0) return _lib_wrong(_SING, name, x, 0, _lib_endless(!is_negative));
#endif
    if (x == 0) return _lib_endless(!is_negative);
    if (IS_LOST(b)) return IS_ENDLESS(b) ? 0 : _lib_wrong(_TLOSS, name, x, 0, _lib_none());
    _lib_bessel(x, &all);
    for (k = 1; k < n; ++k) {
        const real next = 2 * (real)k / x * all.y[1] - all.y[0];
        all.y[0] = all.y[1];
        b.value = all.y[1] = next;
        if (IS_ENDLESS_OR_NONE(b)) return _lib_endless(!is_negative);     /* (from here on it only grows) */
    }
    return is_negative ? -all.y[n != 0] : all.y[n != 0];
}
