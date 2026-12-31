/* outpw: the older name of _outpw */
#include <conio.h>

unsigned __cdecl outpw(unsigned port, unsigned value) { return _outpw(port, value); }
