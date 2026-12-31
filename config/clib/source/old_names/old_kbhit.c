/* kbhit: the older name of _kbhit */
#include <conio.h>

int __cdecl kbhit(void) { return _kbhit(); }
