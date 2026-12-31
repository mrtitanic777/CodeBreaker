/* sinh: the hyperbolic sine */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(sinh)
#endif

double __cdecl sinh(double x) { return _lib_sinh(x); }
