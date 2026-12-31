/* fmod: what a division leaves, with the sign of x */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(fmod)
#endif

double __cdecl fmod(double x, double y) { return _lib_fmod(x, y); }
