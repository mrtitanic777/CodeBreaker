/* acos: the angle with this cosine */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(acos)
#endif

double __cdecl acos(double x) { return _lib_acos(x); }
