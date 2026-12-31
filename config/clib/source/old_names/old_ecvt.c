/* ecvt: the older name of _ecvt */
#include <stdlib.h>

char *__cdecl ecvt(double value, int count, int *point, int *is_negative) { return _ecvt(value, count, point, is_negative); }
