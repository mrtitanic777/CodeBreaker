/* _lib_multiply _lib_divide _lib_digits _lib_digit _lib_nearest: a double and its decimal digits, all of them */
#include <math.h>
#include "decimal.h"

#ifdef _LIB_16
union decimal_room _lib_decimal_room = {{0}};
#endif

/* A double as it lies in memory: 52 bits of the number, 11 of the exponent, the sign. */
union parts {
    double value;
    unsigned long half[2];              /* the lower one first */
};

void __cdecl _lib_multiply(struct decimal *d, int bits) {
    unsigned long carry = 0;
    int i;
    for (i = d->count; i-- > 0;) {
        carry += (unsigned long)d->words[i] << bits;
        d->words[i] = (unsigned short)(carry % 10000);
        carry /= 10000;
    }
    if (carry != 0) {
        const unsigned short last = d->words[MOST_WORDS - 1];
        const int is_full = d->count == MOST_WORDS;
        for (i = is_full ? d->count - 1 : d->count; i > 0; --i) d->words[i] = d->words[i - 1];
        d->words[0] = (unsigned short)carry;
        ++d->point;
        if (!is_full) ++d->count;
        else if (last != 0) d->words[MOST_WORDS - 1] |= 1;
    }
    while (d->count > 0 && d->words[d->count - 1] == 0) --d->count;
}

void __cdecl _lib_divide(struct decimal *d, int bits) {
    const unsigned long mask = (1UL << bits) - 1;
    unsigned long rest = 0;
    int from, to = 0;
    for (from = 0; from < d->count || rest != 0; ++from) {
        unsigned short word;
        if (to == MOST_WORDS) {
            d->words[MOST_WORDS - 1] |= 1;
            break;
        }
        rest = rest * 10000 + (from < d->count ? d->words[from] : 0);
        word = (unsigned short)(rest >> bits);
        rest &= mask;
        if (to == 0 && word == 0) --d->point;       /* (no zeros in front) */
        else d->words[to++] = word;
    }
    d->count = to;
    while (d->count > 0 && d->words[d->count - 1] == 0) --d->count;
}

static const unsigned tens[4] = {1000, 100, 10, 1};

char __cdecl _lib_digit(const struct decimal *d, int number) {
    if (number < 0 || number >= d->length) return '0';
    number += d->zeros;
    return (char)('0' + d->words[number / 4] / tens[number % 4] % 10);
}

/* So many digits stay. 1: the number has one more in front now, for 9.99 became 10.0. */
static int round_to(struct decimal *d, int count) {
    const int end = d->zeros + count;               /* the first digit that goes */
    int word = end / 4;
    const unsigned unit = tens[end % 4];
    const int is_more = d->words[word] / unit % 10 >= 5;
    d->length = count;
    d->words[word] -= (unsigned short)(d->words[word] % (unit * 10));
    if (!is_more) return 0;
    if (count == 0) {
        d->words[0] = 1000;
        d->zeros = 0;
        d->length = 1;
        return 1;
    }
    d->words[word] += (unsigned short)(unit * 10);
    for (; word > 0 && d->words[word] >= 10000; --word) {
        d->words[word] -= 10000;
        ++d->words[word - 1];
    }
    if (d->words[0] >= 10000) {                     /* (all were 9) */
        d->words[0] = 1000;
        d->zeros = 0;
        d->length = 1;
        return 1;
    }
    if (d->zeros > 0 && d->words[0] >= tens[d->zeros - 1]) {
        --d->zeros;
        return 1;
    }
    return 0;
}

int __cdecl _lib_digits(struct decimal *d, double value, int count, int after_point, int room) {
    union parts parts;
    unsigned pieces[4];
    int exponent, i, point, total;
    parts.value = value;
    exponent = (int)(parts.half[1] >> 20 & 0x7ff);
    parts.half[1] &= 0xfffffUL;
    if (exponent != 0) parts.half[1] |= 0x100000UL;
    else exponent = 1;
    exponent -= 1075;                               /* (the 53 bits are a whole number) */
    pieces[0] = (unsigned)(parts.half[1] >> 16);
    pieces[1] = (unsigned)(parts.half[1] & 0xffff);
    pieces[2] = (unsigned)(parts.half[0] >> 16);
    pieces[3] = (unsigned)(parts.half[0] & 0xffff);

    /* the bits made decimal: by 65536, and the next 16 of them */
    d->count = d->point = 5;                          /* (2 to the 53 has 16 digits) */
    for (i = 0; i < 5; ++i) d->words[i] = 0;
    for (i = 0; i < 4; ++i) {
        unsigned long carry = pieces[i];
        int k;
        for (k = 5; k-- > 0;) {
            carry += (unsigned long)d->words[k] << 16;
            d->words[k] = (unsigned short)(carry % 10000);
            carry /= 10000;
        }
    }
    _lib_divide(d, 0);                             /* (takes the zeros away) */
    for (; exponent >= 13; exponent -= 13) _lib_multiply(d, 13);
    if (exponent > 0) _lib_multiply(d, exponent);
    for (; exponent <= -13; exponent += 13) _lib_divide(d, 13);
    if (exponent < 0) _lib_divide(d, -exponent);

    d->zeros = d->length = d->before = 0;
    if (d->count == 0) return 0;
    while (d->words[0] < tens[d->zeros]) ++d->zeros;
    point = 4 * d->point - d->zeros;
    total = 4 * d->count - d->zeros;
    d->before = point;
    if (after_point) count = count > 2000 ? 2000 : point + count;
    if (count > room) count = room;
    if (count < 0) return point;
    if (count < total) point += round_to(d, count);
    else d->length = total;
    while (d->length > 0 && _lib_digit(d, d->length - 1) == '0') --d->length;
    return point;
}

/* The whole part of `d` as two numbers of eight digits. It has no more than four words. */
static void whole(const struct decimal *d, unsigned long *high, unsigned long *low) {
    unsigned long part[4];
    int i;
    for (i = 0; i < 4; ++i) {
        const int at = d->point - 4 + i;
        part[i] = at >= 0 && at < d->count ? d->words[at] : 0;
    }
    *high = part[0] * 10000 + part[1];
    *low = part[2] * 10000 + part[3];
}

#define FEWER_THAN(high, low, h, l) ((high) < (h) || ((high) == (h) && (low) < (l)))
#define BELOW_53_BITS(high, low) FEWER_THAN(high, low, 90071992UL, 54740992UL)      /* 2 to the 53: 9007199254740992 */
#define BELOW_52_BITS(high, low) FEWER_THAN(high, low, 45035996UL, 27370496UL)

double __cdecl _lib_nearest(const char *digits, int length, long exponent, int *range) {
    DECIMAL(d);
    union parts parts;
    ADDRESSED unsigned long high, low;
    unsigned long bits[2];
    int two = 0, i, at, up;
    *range = 0;
    parts.half[0] = parts.half[1] = 0;
    if (exponent < -330) {
        *range = -1;
        return parts.value;
    }
    if (exponent > 310) {
        *range = 1;
        return HUGE_VAL;
    }
    /* four digits to a word, such that the point stands between two words */
    d->point = (int)(exponent + 4000 + 3) / 4 - 1000;
    d->count = 0;
    at = 4 * d->point - (int)exponent;               /* so many zeros in front */
    for (i = 0; i < length; ++d->count) {
        unsigned word = 0;
        int k;
        if (d->count == MOST_WORDS) {                /* (the rest only says that it is more) */
            for (; i < length; ++digits) {
                if (*digits == '.') continue;
                if (*digits != '0') d->words[MOST_WORDS - 1] |= 1;
                ++i;
            }
            break;
        }
        for (k = 0; k < 4; ++k) {
            word *= 10;
            if (at > 0) --at;
            else if (i < length) {
                if (*digits == '.') ++digits;
                word += *digits++ - '0';
                ++i;
            }
        }
        d->words[d->count] = (unsigned short)word;
    }
    _lib_divide(d, 0);

    /* 53 bits before the point, and the power of 2 that belongs to it */
    for (;;) {
        whole(d, &high, &low);
        if (d->point > 5) {
            _lib_divide(d, 13);
            two += 13;
        } else if (d->point > 4 || !BELOW_53_BITS(high, low)) {
            _lib_divide(d, 1);
            ++two;
        } else if (!BELOW_52_BITS(high, low) || two <= -1074) {
            break;
        } else if (d->point <= 2 && two > -1074 + 13) {
            _lib_multiply(d, 13);
            two -= 13;
        } else {
            _lib_multiply(d, 1);
            --two;
        }
    }
    /* the rest behind the point: more than a half, or a half of an odd one */
    up = 0;
    if (d->point >= 0 && d->point < d->count) {
        const unsigned rest = d->words[d->point];
        up = rest > 5000 || (rest == 5000 && (d->point + 1 < d->count || (low & 1)));
    }
    if (up && ++low == 100000000UL) {
        low = 0;
        ++high;
    }
    /* high times 100000000 and low, as bits: by way of 16 bits at a time */
    {
        unsigned long piece[4], carry = low;
        piece[0] = (high & 0xffff) * 0xe100UL;      /* 100000000 is 0x5f5e100 */
        piece[1] = (high & 0xffff) * 0x5f5UL;
        piece[2] = (high >> 16) * 0xe100UL;
        piece[3] = (high >> 16) * 0x5f5UL;
        carry = (piece[0] & 0xffff) + (low & 0xffff);
        bits[0] = carry & 0xffff;
        carry = (carry >> 16) + (piece[0] >> 16) + (low >> 16) + (piece[1] & 0xffff) + (piece[2] & 0xffff);
        bits[0] |= (carry & 0xffff) << 16;
        bits[1] = (carry >> 16) + (piece[1] >> 16) + (piece[2] >> 16) + piece[3];
    }
    if (bits[1] & 0x200000UL) {                     /* (rounded up to 2 to the 53, which is even) */
        bits[1] >>= 1;
        ++two;
    }
    if (two > 971) {
        *range = 1;
        return HUGE_VAL;
    }
    if (bits[1] & 0x100000UL) bits[1] = (bits[1] & 0xfffffUL) | (unsigned long)(two + 1075) << 20;
    if ((bits[0] | bits[1]) == 0) *range = -1;
    parts.half[0] = bits[0];
    parts.half[1] = bits[1];
    return parts.value;
}
