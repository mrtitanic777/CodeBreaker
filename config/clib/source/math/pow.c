/* pow: x to the power of y */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(pow)
#endif

real __cdecl pow(real x, real y) { return _lib_pow(x, y); }
