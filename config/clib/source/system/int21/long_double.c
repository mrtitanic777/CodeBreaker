/* _lib_take_long_double _lib_long_number: a long double of 80 bits, its bits and its text */
#include <math.h>
#include "../../numbers/decimal.h"

/* A long double may have more than 11,000 digits. The first 200 are kept, or some more, and whether there is anything behind them. */
#define LONG_WORDS 60

/* 64 bits of the number, the lowest first, with the one before the point; 15 of the exponent, the sign. */
union parts {
    long double value;
    unsigned short word[5];
};

void __cdecl _lib_take_long_double(struct binary *b, long double value) {
    union parts parts;
    int exponent, i;
    parts.value = value;
    exponent = parts.word[4] & 0x7fff;
    b->is_negative = parts.word[4] >> 15;
    b->none = 0;
    b->most_words = LONG_WORDS;
    if (exponent == 0x7fff) {
        if ((parts.word[0] | parts.word[1] | parts.word[2]) == 0 && (parts.word[3] & 0x3fff) == 0)
            b->none = !(parts.word[3] & 0x4000) ? "1#INF" : b->is_negative ? "1#IND" : "1#QNAN";
        else b->none = parts.word[3] & 0x4000 ? "1#QNAN" : "1#SNAN";
    }
    b->exponent = (exponent != 0 ? exponent : 1) - 16446;       /* (the 64 bits are a whole number) */
    for (i = 0; i < 4; ++i) b->piece[i] = parts.word[3 - i];
}

long double __cdecl _lib_long_number(const char *text, const char **end, int *range) {
    static const struct room room = {{1844, 6744, 737, 955, 1616}, {922, 3372, 368, 5477, 5808}, -16445, 16320, -4960, 4940, LONG_WORDS};
    ADDRESSED struct binary b;
    union parts parts;
    int i;
    *range = _lib_read_number(&b, &room, text, end);
    parts.value = 0;
    if (*range > 0) parts.value = _LHUGE_VAL;
    else if (*range == 0) {
        for (i = 0; i < 4; ++i) parts.word[3 - i] = b.piece[i];
        if (b.piece[0] & 0x8000U) parts.word[4] = (unsigned short)(b.exponent + 16446);
    }
    if (b.is_negative) parts.word[4] |= 0x8000U;
    return parts.value;
}
