/* atof: a number from a text */
#include <errno.h>
#include <stdlib.h>
#include "decimal.h"

double __cdecl atof(const char *text) {
    const char *behind;
    int range;
    const double value = _lib_number(text, &behind, &range);
    if (range != 0) errno = ERANGE;
    return value;
}
