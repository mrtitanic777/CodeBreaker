/* ldiv: a division, and what is left over */
#include <stdlib.h>

/* (C leaves it open which way / rounds with a negative number, but not here) */
ldiv_t __cdecl ldiv(long number, long by) {
    ldiv_t result;
    result.quot = number / by;
    result.rem = number % by;
    if (number >= 0 && result.rem < 0) {
        ++result.quot;
        result.rem -= by;
    }
    return result;
}
