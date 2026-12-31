/* _lib_first_kind: the Bessel functions of the first kind, of any order */
#include "bessel.h"

#define TOO_LARGE ((real)1e100)

/* From 2 on, and `x` not above `n`: downwards as in bessel.c. What grows too large is made smaller on the way. */
static real downwards(int n, real x) {
    long order = (n + (long)_lib_x_sqrt((real)200 * n)) & ~1L;
    real above = 0, here = 1, sum = 0, result = 0;
    for (; order > 0; --order) {
        const real below = 2 * (real)order / x * here - above;
        if (order == n) result = here;
        if (order % 2 == 0) sum += 2 * here;
        above = here;
        here = below;
        if (here > TOO_LARGE || here < -TOO_LARGE) {
            here /= TOO_LARGE;
            above /= TOO_LARGE;
            sum /= TOO_LARGE;
            result /= TOO_LARGE;
        }
    }
    return result / (sum + here);
}

/* The first term of the power series, where the second is nothing beside it. */
static real near_nothing(int n, real x) {
    real result = 1;
    int k;
    for (k = 1; k <= n && result != 0; ++k) result *= x / 2 / k;
    return result;
}

real __cdecl _lib_first_kind(char *name, int n, real x) {
    union bits b;
    int is_negative = 0, k;
    real result;
    ADDRESSED struct both_kinds all;
    b.value = x;
    if (IS_NONE(b)) return _lib_wrong(_DOMAIN, name, x, 0, x);
    if (n < 0) {
        n = -n;
        is_negative = n % 2;
    }
    if (IS_NEGATIVE(b) && n % 2 != 0) is_negative = !is_negative;
    DROP_SIGN(b);
    if (IS_LOST(b)) return IS_ENDLESS(b) ? 0 : _lib_wrong(_TLOSS, name, x, 0, _lib_none());
    if (b.value == 0) {
        result = n == 0;
    } else if (n > 1 && b.value <= n) {
        result = b.value < (real)1e-10 ? near_nothing(n, b.value) : downwards(n, b.value);
    } else {
        _lib_bessel(b.value, &all);
        for (k = 1; k < n; ++k) {
            const real next = 2 * (real)k / b.value * all.j[1] - all.j[0];
            all.j[0] = all.j[1];
            all.j[1] = next;
        }
        result = all.j[n != 0];
    }
    return is_negative && result != 0 ? -result : result;
}
