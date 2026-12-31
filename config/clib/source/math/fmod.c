/* fmod: what a division leaves, with the sign of x */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(fmod)
#endif

real __cdecl fmod(real x, real y) { return _lib_fmod(x, y); }
