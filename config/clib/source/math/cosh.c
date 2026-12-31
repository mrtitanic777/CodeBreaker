/* cosh: the hyperbolic cosine */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(cosh)
#endif

real __cdecl cosh(real x) { return _lib_cosh(x); }
