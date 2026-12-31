/* _j1: the Bessel function of the first kind and the order 1 */
#include "bessel.h"

real __cdecl _j1(real x) { return _lib_first_kind(NAME("_j1"), 1, x); }
