/* _lib_multiply _lib_divide _lib_digits _lib_digit _lib_nearest: a number and its decimal digits, all of them */
#include "decimal.h"

#ifdef _LIB_16
union decimal_room _lib_decimal_room = {{0}};
#endif

/* The two steps of all this. In 16 bits the processor does each with two instructions, where C has only calls for numbers of 32 bits. */

/* `four` times `by` and what was carried: its last four digits. The others are carried. */
static unsigned times(unsigned four, unsigned by, unsigned *carry) {
#ifdef _LIB_16
    unsigned other = *carry;
    __asm {
        mov     ax, four
        mul     by
        add     ax, other
        adc     dx, 0
        mov     cx, 10000
        div     cx
        mov     other, ax
        mov     four, dx
    }
    *carry = other;
    return four;
#else
    const unsigned all = four * by + *carry;
    *carry = all / 10000;
    return all % 10000;
#endif
}

/* The rest from before and `four` behind it, by `by`. */
static unsigned share(unsigned four, unsigned by, unsigned *rest) {
#ifdef _LIB_16
    unsigned other = *rest;
    __asm {
        mov     ax, other
        mov     cx, 10000
        mul     cx
        add     ax, four
        adc     dx, 0
        div     by
        mov     four, ax
        mov     other, dx
    }
    *rest = other;
    return four;
#else
    const unsigned all = *rest * 10000 + four;
    *rest = all % by;
    return all / by;
#endif
}

void __cdecl _lib_multiply(struct decimal *d, int bits) {
    ADDRESSED unsigned carry;
    int i;
    carry = 0;
    for (i = d->count; i-- > 0;) d->words[i] = (unsigned short)times(d->words[i], 1U << bits, &carry);
    if (carry != 0) {
        const unsigned short last = d->words[d->most - 1];
        const int is_full = d->count == d->most;
        for (i = is_full ? d->count - 1 : d->count; i > 0; --i) d->words[i] = d->words[i - 1];
        d->words[0] = (unsigned short)carry;
        ++d->point;
        if (!is_full) ++d->count;
        else if (last != 0) d->words[d->most - 1] |= 1;
    }
    while (d->count > 0 && d->words[d->count - 1] == 0) --d->count;
}

void __cdecl _lib_divide(struct decimal *d, int bits) {
    ADDRESSED unsigned rest;
    int from, to = 0;
    rest = 0;
    for (from = 0; from < d->count || rest != 0; ++from) {
        unsigned short word;
        if (to == d->most) {
            d->words[d->most - 1] |= 1;
            break;
        }
        word = (unsigned short)share(from < d->count ? d->words[from] : 0, 1U << bits, &rest);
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

int __cdecl _lib_digits(struct decimal *d, const struct binary *value, int count, int after_point, int room) {
    int exponent = value->exponent, i, point, total;

    d->most = value->most_words;
    /* the bits made decimal: by 256, and the next 8 of them */
    d->count = d->point = 5;                          /* (2 to the 64 has 20 digits) */
    for (i = 0; i < 5; ++i) d->words[i] = 0;
    for (i = 0; i < 8; ++i) {
        ADDRESSED unsigned carry;
        int k;
        carry = i % 2 == 0 ? value->piece[i / 2] >> 8 : value->piece[i / 2] & 0xff;
        for (k = 5; k-- > 0;) d->words[k] = (unsigned short)times(d->words[k], 256, &carry);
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

/* Whether the whole part of `d`, of five words at most, is below this number of five. */
static int is_below(const struct decimal *d, const unsigned short *limit) {
    int i;
    for (i = 0; i < 5; ++i) {
        const int at = d->point - 5 + i;
        const unsigned short word = (unsigned short)(at >= 0 && at < d->count ? d->words[at] : 0);
        if (word != limit[i]) return word < limit[i];
    }
    return 0;
}

int __cdecl _lib_nearest(struct binary *to, const struct room *room, const char *digits, int length, long exponent) {
    DECIMAL(d);
    int two = 0, i, at, up;
    d->most = room->most_words;
    for (i = 0; i < 4; ++i) to->piece[i] = 0;
    to->exponent = 0;
    if (exponent < room->least_ten) return -1;
    if (exponent > room->most_ten) return 1;
    /* four digits to a word, such that the point stands between two words */
    d->point = (int)(exponent + 8000 + 3) / 4 - 2000;
    d->count = 0;
    at = 4 * d->point - (int)exponent;               /* so many zeros in front */
    for (i = 0; i < length; ++d->count) {
        unsigned word = 0;
        int k;
        if (d->count == d->most) {                /* (the rest only says that it is more) */
            for (; i < length; ++digits) {
                if (*digits == '.') continue;
                if (*digits != '0') d->words[d->most - 1] |= 1;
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

    /* all its bits before the point, and the power of 2 that belongs to it */
    for (;;) {
        if (d->point > 6) {
            _lib_divide(d, 13);
            two += 13;
        } else if (d->point > 5 || !is_below(d, room->limit)) {
            _lib_divide(d, 1);
            ++two;
        } else if (!is_below(d, room->half) || two <= room->least) {
            break;
        } else if (d->point <= 2 && two > room->least + 13) {
            _lib_multiply(d, 13);
            two -= 13;
        } else {
            _lib_multiply(d, 1);
            --two;
        }
    }
    /* the whole part in bits; then the rest behind the point: more than a half, or a half of an odd one */
    for (i = 0; i < d->point; ++i) {
        unsigned long carry = i < d->count ? d->words[i] : 0;
        int k;
        for (k = 4; k-- > 0;) {
            carry += (unsigned long)to->piece[k] * 10000;
            to->piece[k] = (unsigned short)carry;
            carry >>= 16;
        }
    }
    up = 0;
    if (d->point >= 0 && d->point < d->count) {
        const unsigned rest = d->words[d->point];
        up = rest > 5000 || (rest == 5000 && (d->point + 1 < d->count || (to->piece[3] & 1)));
    }
    for (i = 3; up && i >= 0; --i) up = ++to->piece[i] == 0;
    if (up) {                                       /* (2 to the 64) */
        to->piece[0] = 0x8000;
        ++two;
    }
    to->exponent = two;
    if (two > room->most) return 1;
    return (to->piece[0] | to->piece[1] | to->piece[2] | to->piece[3]) == 0 ? -1 : 0;
}
