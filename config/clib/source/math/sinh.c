/* sinh: the hyperbolic sine */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(sinh)
#endif

real __cdecl sinh(real x) { return _lib_sinh(x); }
