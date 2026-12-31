/* _yn: the Bessel function of the second kind and the order n */
#include "bessel.h"

real __cdecl _yn(int n, real x) { return _lib_second_kind(NAME("_yn"), n, x); }
