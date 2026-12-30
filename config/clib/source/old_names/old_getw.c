/* getw: the older name of _getw */
#include <stdio.h>

int __cdecl getw(FILE *stream) { return _getw(stream); }
