/* fcvt: the older name of _fcvt */
#include <stdlib.h>

char *__cdecl fcvt(double value, int count, int *point, int *is_negative) { return _fcvt(value, count, point, is_negative); }
