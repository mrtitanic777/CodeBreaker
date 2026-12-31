/* outp: the older name of _outp */
#include <conio.h>

int __cdecl outp(unsigned port, int value) { return _outp(port, value); }
