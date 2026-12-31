/* inp: the older name of _inp */
#include <conio.h>

int __cdecl inp(unsigned port) { return _inp(port); }
