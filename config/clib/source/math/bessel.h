/* bessel.h -- what the Bessel functions share. */
#ifndef BESSEL_H
#define BESSEL_H

#include "numbers.h"

/* Of the first and the second kind, `n` 0 and 1, for an ordinary x above 0 that is not lost. */
struct both_kinds {
    real j[2], y[2];
};
void __cdecl _lib_bessel(real x, struct both_kinds *all);

/* The function itself, with all that may be wrong. */
real __cdecl _lib_first_kind(char *name, int n, real x);
real __cdecl _lib_second_kind(char *name, int n, real x);

#endif
