/* _lib_take_double _lib_number: a double, its bits and its text */
#include <math.h>
#include "decimal.h"

/* A double as it lies in memory: 52 bits of the number, 11 of the exponent, the sign. */
union parts {
    double value;
    unsigned long half[2];              /* the lower one first */
};

void __cdecl _lib_take_double(struct binary *b, double value) {
    union parts parts;
    unsigned long high;
    int exponent;
    parts.value = value;
    high = parts.half[1] & 0xfffffUL;
    exponent = (int)(parts.half[1] >> 20 & 0x7ff);
    b->is_negative = parts.half[1] >> 31 != 0;
    b->none = 0;
    b->most_words = MOST_WORDS;
    if (exponent == 0x7ff) {
        if ((high & 0x7ffffUL) == 0 && parts.half[0] == 0) b->none = high == 0 ? "1#INF" : b->is_negative ? "1#IND" : "1#QNAN";
        else b->none = high & 0x80000UL ? "1#QNAN" : "1#SNAN";
    }
    if (exponent != 0) high |= 0x100000UL;
    else exponent = 1;
    b->exponent = exponent - 1075;                  /* (the 53 bits are a whole number) */
    b->piece[0] = (unsigned short)(high >> 16);
    b->piece[1] = (unsigned short)high;
    b->piece[2] = (unsigned short)(parts.half[0] >> 16);
    b->piece[3] = (unsigned short)parts.half[0];
}

double __cdecl _lib_number(const char *text, const char **end, int *range) {
    static const struct room room = {{0, 9007, 1992, 5474, 992}, {0, 4503, 5996, 2737, 496}, -1074, 971, -330, 310, MOST_WORDS};
    ADDRESSED struct binary b;
    union parts parts;
    unsigned long high;
    *range = _lib_read_number(&b, &room, text, end);
    parts.half[0] = parts.half[1] = 0;
    if (*range > 0) parts.value = HUGE_VAL;
    else if (*range == 0) {
        high = (unsigned long)b.piece[0] << 16 | b.piece[1];
        if (high & 0x200000UL) {                    /* (rounded up to 2 to the 53, which is even) */
            high >>= 1;
            ++b.exponent;
        }
        if (b.exponent > 971) {
            *range = 1;
            parts.value = HUGE_VAL;
        } else {
            if (high & 0x100000UL) high = (high & 0xfffffUL) | (unsigned long)(b.exponent + 1075) << 20;
            parts.half[0] = (unsigned long)b.piece[2] << 16 | b.piece[3];
            parts.half[1] = high;
        }
    }
    if (b.is_negative) parts.half[1] |= 0x80000000UL;
    return parts.value;
}
