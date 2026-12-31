/* _lib_bessel: the Bessel functions of the orders 0 and 1 */
#include "bessel.h"

#define TWO_BY_PI ((real)0.636619772367581343075535053490057448L)
#define PI ((real)3.14159265358979323846264338327950288L)
#define EULERS ((real)0.577215664901532860606512090082402431L)

/* The first terms of the power series. */
static void near_nothing(real x, struct both_kinds *all) {
    const real q = x * x / 4;
    all->j[0] = 1 - q + q * q / 4;
    all->j[1] = x / 2 * (1 - q / 2 + q * q / 12);
    all->y[0] = TWO_BY_PI * ((_lib_x_log(x / 2) + EULERS) * all->j[0] + q - 3 * q * q / 8);
    all->y[1] = (all->j[1] * all->y[0] - TWO_BY_PI / x) / all->j[0];
}

/* Downwards from an order whose function is nothing beside the others: each follows from the two above it, but for one factor for all. That comes from
   J0 + 2 J2 + 2 J4 + ... = 1. Those of the second kind are sums of the same ones. */
static void downwards(real x, struct both_kinds *all) {
    int order = x < 1 ? 24 : ((int)x + 46) & ~1;
    real above = 0, here = (real)1e-30, sum = 0, even = 0, odd = 0, logarithm;
    for (; order > 0; --order) {
        const real below = 2 * order / x * here - above;
        const int half = order / 2;
        const int is_added = half % 2 != 0;         /* (the signs in both sums go to and fro) */
        if (order % 2 == 0) {
            sum += 2 * here;
            even += (is_added ? here : -here) / half;
        } else if (order > 1) {
            odd += (is_added ? here : -here) * order / ((real)half * (half + 1));
        }
        above = here;
        here = below;
    }
    sum += here;
    all->j[0] = here / sum;
    all->j[1] = above / sum;
    logarithm = _lib_x_log(x / 2) + EULERS;
    all->y[0] = TWO_BY_PI * (logarithm * all->j[0] + 2 * (even / sum));
    all->y[1] = TWO_BY_PI * ((logarithm - 1) * all->j[1] - all->j[0] / x + odd / sum);
}

/* The series in 1/x, which is good until its terms grow again; from 25 on they are nothing before that. */
static void far_out(real x, struct both_kinds *all) {
    const real sine = _lib_x_sin(x), cosine = _lib_x_cos(x), size = 1 / _lib_x_sqrt(PI * x);
    const real sum = cosine + sine, difference = sine - cosine;
    int n;
    for (n = 0; n < 2; ++n) {
        real term = 1, p = 1, q = 0;
        int k;
        for (k = 1; k < 50; ++k) {
            const real next = term * (4 * n - (real)(2 * k - 1) * (2 * k - 1)) / (8 * k * x);
            if (next == 0 || p + next == p && q + next == q) break;
            term = next;
            switch (k % 4) {
            case 0: p += term; break;
            case 1: q += term; break;
            case 2: p -= term; break;
            default: q -= term;
            }
        }
        all->j[n] = size * (n == 0 ? p * sum - q * difference : p * difference + q * sum);
        all->y[n] = size * (n == 0 ? p * difference + q * sum : q * difference - p * sum);
    }
}

void __cdecl _lib_bessel(real x, struct both_kinds *all) {
    if (x < (real)0.001) near_nothing(x, all);
    else if (x < 25) downwards(x, all);
    else far_out(x, all);
}
