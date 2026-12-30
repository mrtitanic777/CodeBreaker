/* exp: e to the power of x */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(exp)
#endif

double __cdecl exp(double x) { return _lib_exp(x); }
