/* acos: the angle with this cosine */
#include "numbers.h"

#ifdef _MSC_VER
#pragma function(acos)
#endif

real __cdecl acos(real x) { return _lib_acos(x); }
