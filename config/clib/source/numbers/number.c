/* _lib_read_number: the number a text begins with */
#include <ctype.h>
#include "decimal.h"

#define IS_DIGIT(c) ((unsigned)(c) - '0' < 10)

int __cdecl _lib_read_number(struct binary *to, const struct room *room, const char *text, const char **end) {
    const char *at = text, *first = 0;              /* the first digit that counts */
    int length = 0, any = 0, is_negative = 0, behind_point = 0;
    long exponent = 0;                              /* where the point is, from there on */
    int range;
    to->piece[0] = to->piece[1] = to->piece[2] = to->piece[3] = 0;
    to->exponent = to->is_negative = 0;
    to->none = 0;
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
        if (first == 0) first = at;
        if (length < 0x7fff) ++length;              /* (the others change nothing) */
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
    range = length == 0 ? 0 : _lib_nearest(to, room, first, length, exponent);
    to->is_negative = is_negative;
    return range;
}
