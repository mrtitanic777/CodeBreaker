/* cosh: the hyperbolic cosine */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(cosh)
#endif

double __cdecl cosh(double x) { return _lib_cosh(x); }
