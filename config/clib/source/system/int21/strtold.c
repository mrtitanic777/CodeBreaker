/* _strtold: a long double from a text */
#include <errno.h>
#include <stdlib.h>
#include "../../numbers/decimal.h"

long double __cdecl _strtold(const char *text, char **end) {
    ADDRESSED const char *behind;
    ADDRESSED int range;
    const long double value = _lib_long_number(text, &behind, &range);
    if (end != 0) *end = (char *)behind;
    if (range != 0) errno = ERANGE;
    return value;
}
