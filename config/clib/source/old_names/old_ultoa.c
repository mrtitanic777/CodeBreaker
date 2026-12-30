/* ultoa: the older name of _ultoa */
#include <stdlib.h>

char *__cdecl ultoa(unsigned long number, char *to, int base) { return _ultoa(number, to, base); }
