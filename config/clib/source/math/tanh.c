/* tanh: the hyperbolic tangent */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(tanh)
#endif

real __cdecl tanh(real x) { return _lib_tanh(x); }
