/* pow: x to the power of y */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(pow)
#endif

double __cdecl pow(double x, double y) { return _lib_pow(x, y); }
