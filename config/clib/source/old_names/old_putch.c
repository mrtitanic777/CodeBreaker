/* putch: the older name of _putch */
#include <conio.h>

int __cdecl putch(int c) { return _putch(c); }
