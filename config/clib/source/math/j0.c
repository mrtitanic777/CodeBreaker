/* _j0: the Bessel function of the first kind and the order 0 */
#include "bessel.h"

real __cdecl _j0(real x) { return _lib_first_kind(NAME("_j0"), 0, x); }
