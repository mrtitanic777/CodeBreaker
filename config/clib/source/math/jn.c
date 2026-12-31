/* _jn: the Bessel function of the first kind and the order n */
#include "bessel.h"

real __cdecl _jn(int n, real x) { return _lib_first_kind(NAME("_jn"), n, x); }
