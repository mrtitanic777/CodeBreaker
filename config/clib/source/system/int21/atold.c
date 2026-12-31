/* _atold: a long double from a text */
#include <stdlib.h>
#include "../../numbers/decimal.h"

/* (errno stays as it is, unlike with atof: so it was in 1.52c) */
long double __cdecl _atold(const char *text) {
    ADDRESSED const char *behind;
    ADDRESSED int range;
    return _lib_long_number(text, &behind, &range);
}
