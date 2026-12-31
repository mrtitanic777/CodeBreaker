/* bdos: the older name of _bdos */
#include <dos.h>

int __cdecl bdos(int function, unsigned int dx, unsigned int al) { return _bdos(function, dx, al); }
