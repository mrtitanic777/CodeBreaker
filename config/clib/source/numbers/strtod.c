/* strtod: a number from a text */
#include <errno.h>
#include <stdlib.h>
#include "decimal.h"

double __cdecl strtod(const char *text, char **end) {
    ADDRESSED const char *behind;
    ADDRESSED int range;
    const double value = _lib_number(text, &behind, &range);
    if (end != 0) *end = (char *)behind;
    if (range != 0) errno = ERANGE;
    return value;
}
