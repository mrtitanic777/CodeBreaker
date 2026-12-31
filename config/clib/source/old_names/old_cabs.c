/* cabs: the older name of _cabs */
#include <math.h>

double __cdecl cabs(struct _complex z) { return _cabs(z); }
