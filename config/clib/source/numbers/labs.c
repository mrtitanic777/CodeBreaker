/* labs: a number without its sign */
#include <stdlib.h>

#ifdef _MSC_VER
#pragma function(labs)
#endif

long __cdecl labs(long number) { return number < 0 ? -number : number; }
