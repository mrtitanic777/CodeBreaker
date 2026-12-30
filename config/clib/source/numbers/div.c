/* div: a division, and what is left over */
#include <stdlib.h>

/* (C leaves it open which way / rounds with a negative number, but not here) */
div_t __cdecl div(int number, int by) {
    div_t result;
    result.quot = number / by;
    result.rem = number % by;
    if (number >= 0 && result.rem < 0) {
        ++result.quot;
        result.rem -= by;
    }
    return result;
}
