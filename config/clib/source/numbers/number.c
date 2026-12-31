/* _lib_number: the number a text begins with */
#include <ctype.h>
#include "decimal.h"

#define IS_DIGIT(c) ((unsigned)(c) - '0' < 10)

double __cdecl _lib_number(const char *text, const char **end, int *range) {
    LARGE char digits[4 * MOST_WORDS];
    const char *at = text;
    int length = 0, any = 0, is_negative = 0, behind_point = 0;
    long exponent = 0;                              /* where the point is, from the first digit that counts */
    double value;
    *range = 0;
    *end = text;
    while (_isctype((unsigned char)*at, _SPACE)) ++at;
    if (*at == '-' || *at == '+') is_negative = *at++ == '-';
    for (;; ++at) {
        if (*at == '.' && !behind_point) {
            behind_point = 1;
            continue;
        }
        if (!IS_DIGIT(*at)) break;
        any = 1;
        if (length == 0 && *at == '0') {
            exponent -= behind_point;
            continue;
        }
        if (length < (int)sizeof(digits)) digits[length++] = *at;
        else if (*at != '0') digits[sizeof(digits) - 1] = '1';      /* (it is more than the digits kept) */
        exponent += !behind_point;
    }
    if (!any) return 0;
    *end = at;
    if (*at == 'e' || *at == 'E' || *at == 'd' || *at == 'D') {
        const char *digit = at + 1;
        const int is_below = *digit == '-';
        long more = 0;
        if (*digit == '-' || *digit == '+') ++digit;
        if (IS_DIGIT(*digit)) {
            for (; IS_DIGIT(*digit); ++digit)
                if (more < 100000000L) more = more * 10 + (*digit - '0');
            exponent += is_below ? -more : more;
            *end = digit;
        }
    }
    value = length == 0 ? 0 : _lib_nearest(digits, length, exponent, range);
    return is_negative ? -value : value;
}
