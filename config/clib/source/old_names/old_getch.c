/* getch: the older name of _getch */
#include <conio.h>

int __cdecl getch(void) { return _getch(); }
