/* asin: the angle with this sine */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(asin)
#endif

double __cdecl asin(double x) { return _lib_asin(x); }
