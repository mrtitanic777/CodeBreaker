/* putw: the older name of _putw */
#include <stdio.h>

int __cdecl putw(int number, FILE *stream) { return _putw(number, stream); }
