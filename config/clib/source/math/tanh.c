/* tanh: the hyperbolic tangent */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(tanh)
#endif

double __cdecl tanh(double x) { return _lib_tanh(x); }
