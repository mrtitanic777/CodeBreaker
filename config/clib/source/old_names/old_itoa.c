/* itoa: the older name of _itoa */
#include <stdlib.h>

char *__cdecl itoa(int number, char *to, int base) { return _itoa(number, to, base); }
