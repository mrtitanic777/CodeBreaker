/* swab: the older name of _swab */
#include <stdlib.h>

void __cdecl swab(char *from, char *to, int count) { _swab(from, to, count); }
