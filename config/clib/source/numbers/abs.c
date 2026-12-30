/* abs: a number without its sign */
#include <stdlib.h>

#ifdef _MSC_VER
#pragma function(abs)
#endif

int __cdecl abs(int number) { return number < 0 ? -number : number; }
