/* wcstod: a number from a text */
#include <errno.h>
#include <wchar.h>
#include "../numbers/decimal.h"

#define IS_DIGIT(c) ((unsigned)(c) - '0' < 10)
#define IS_SPACE(c) ((c) == ' ' || ((c) >= 9 && (c) <= 13))

/* No double, nor the middle between two, has more digits than 768: of all behind these it only counts whether one is not 0. */
#define MOST_DIGITS 800
#define MOST_EXPONENT 100000000L

/* The number is written once more, its digits and a power of ten, for the reader of narrow texts. */
double __cdecl wcstod(const wchar_t *text, wchar_t **end) {
    char number[1 + MOST_DIGITS + 1 + 1 + 1 + 10 + 1];
    const wchar_t *at = text;
    const char *behind;
    long power = 0;
    int n = 0, digits = 0, any = 0, behind_point = 0, has_more = 0, range, i;
    double value;
    if (end != 0) *end = (wchar_t *)text;
    while (IS_SPACE(*at)) ++at;
    if (*at == '-' || *at == '+')
        if (*at++ == '-') number[n++] = '-';
    for (;; ++at) {
        if (*at == '.' && !behind_point) {
            behind_point = 1;
            continue;
        }
        if (!IS_DIGIT(*at)) break;
        any = 1;
        if (digits == MOST_DIGITS) {
            has_more |= *at != '0';
            power += !behind_point;
        } else {
            if (digits > 0 || *at != '0') {
                number[n++] = (char)*at;
                ++digits;
            }
            power -= behind_point;
        }
    }
    if (!any) return 0;
    if (end != 0) *end = (wchar_t *)at;
    if (*at == 'e' || *at == 'E' || *at == 'd' || *at == 'D') {
        const int is_below = *++at == '-';
        long more = 0;
        if (*at == '-' || *at == '+') ++at;
        if (IS_DIGIT(*at)) {
            for (; IS_DIGIT(*at); ++at)
                if (more < MOST_EXPONENT) more = more * 10 + (*at - '0');
            power += is_below ? -more : more;
            if (end != 0) *end = (wchar_t *)at;
        }
    }
    if (digits == 0) number[n++] = '0';
    if (has_more) {
        number[n++] = '1';
        --power;
    }
    number[n++] = 'e';
    number[n++] = (char)(power < 0 ? '-' : '+');
    if (power < 0) power = -power;
    for (i = 10; i-- > 0; power /= 10) number[n + i] = (char)('0' + power % 10);
    number[n + 10] = 0;
    value = _lib_number(number, &behind, &range);
    if (range != 0) errno = ERANGE;
    return value;
}
