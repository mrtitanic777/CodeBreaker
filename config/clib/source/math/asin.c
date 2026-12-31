/* asin: the angle with this sine */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(asin)
#endif

real __cdecl asin(real x) { return _lib_asin(x); }
