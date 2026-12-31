/* _y0: the Bessel function of the second kind and the order 0 */
#include "bessel.h"

real __cdecl _y0(real x) { return _lib_second_kind(NAME("_y0"), 0, x); }
