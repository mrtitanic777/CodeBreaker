/* _y1: the Bessel function of the second kind and the order 1 */
#include "bessel.h"

real __cdecl _y1(real x) { return _lib_second_kind(NAME("_y1"), 1, x); }
