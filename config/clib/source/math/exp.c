/* exp: e to the power of x */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(exp)
#endif

real __cdecl exp(real x) { return _lib_exp(x); }
