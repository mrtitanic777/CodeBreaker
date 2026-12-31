/* gcvt: the older name of _gcvt */
#include <stdlib.h>

char *__cdecl gcvt(double value, int count, char *to) { return _gcvt(value, count, to); }
