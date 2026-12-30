/* ltoa: the older name of _ltoa */
#include <stdlib.h>

char *__cdecl ltoa(long number, char *to, int base) { return _ltoa(number, to, base); }
