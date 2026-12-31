/* cputs: the older name of _cputs */
#include <conio.h>

int __cdecl cputs(const char *text) { return _cputs(text); }
