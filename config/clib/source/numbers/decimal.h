/* decimal.h -- a number with all its decimal digits, from its bits and to them. */
#ifndef DECIMAL_H
#define DECIMAL_H

#include "../library.h"

/* A number in its bits: `piece` (the highest first, 64 bits) times 2 to the `exponent`. `none` says why it is no number: 1#INF and so on. */
struct binary {
    unsigned short piece[4];
    int exponent;
    int is_negative;
    int most_words;                     /* (so many words are kept of its digits) */
    const char *none;
};
void __cdecl _lib_take_double(struct binary *b, double value);

/* How many of them a kind of number has: 2 to that, and half of it, in words of four decimal digits, and the least and the greatest exponent. */
struct room {
    unsigned short limit[5], half[5];
    int least, most;
    int least_ten, most_ten;            /* (beyond these powers of ten it is surely too small, or too large) */
    int most_words;
};

/* Four digits in each word, the highest first; `point` words of them stand before the decimal point (also less than none, or
   more than there are). The longest double has 767 digits; of a long double of 80 bits fewer are kept, and whether there are more. */
#define MOST_WORDS 200
struct decimal {
    int count, point;
    int most;                           /* (so many words are kept) */
    int zeros, length, before;          /* (of _lib_digits: in front of the first digit, of the digits, where the point stood before they were rounded) */
    unsigned short words[MOST_WORDS];
};

/* DECIMAL(d); declares one for a function, by a pointer. In 16 bits it is the same for all: none of them calls another. scanf keeps the text of
   its number at the end of that, from where _lib_nearest takes it digit by digit while it fills the words, four digits to one, from the front. */
#ifdef _LIB_16
union decimal_room {
    struct decimal decimal;
    char text[sizeof(struct decimal)];
};
extern union decimal_room _lib_decimal_room;
#define DECIMAL(d) struct decimal *const d = &_lib_decimal_room.decimal
#else
#define DECIMAL(d) struct decimal d##_room, *const d = &d##_room
#endif

/* `d` times 2 to the `bits`, or by it; up to 13 at once. What has no room at the end leaves a 1 there. */
void __cdecl _lib_multiply(struct decimal *d, int bits);
void __cdecl _lib_divide(struct decimal *d, int bits);

/* `d` becomes the digits of `value`, which is a number; its sign does not count. Rounded, a half upwards, to `count` digits, or if
   `after_point` to so many behind the point, and to no more than `room`. `length` counts them without the zeros at the end.
   The point stands before the digit of the number given back: 1 for 3.14, 0 for 0.314, -1 for 0.0314. */
int __cdecl _lib_digits(struct decimal *d, const struct binary *value, int count, int after_point, int room);
/* The digit of that number, from 0 on: '0' behind the last one, and before the first. */
char __cdecl _lib_digit(const struct decimal *d, int number);

/* The number nearest to 0.DIGITS times 10 to the `exponent`, of two the even one. The first digit is not 0; a point among them is passed over. Gives 1 if it is too large, -1 if it
   is too small; then `to` is not a number that counts. */
int __cdecl _lib_nearest(struct binary *to, const struct room *room, const char *digits, int length, long exponent);

/* The number a text begins with; `end` is where it ends, `text` itself if there is none. */
int __cdecl _lib_read_number(struct binary *to, const struct room *room, const char *text, const char **end);
/* The same as a double, as strtod. */
double __cdecl _lib_number(const char *text, const char **end, int *range);

/* And for a long double, where that is another kind of number. */
#ifdef _LIB_16
void __cdecl _lib_take_long_double(struct binary *b, long double value);
long double __cdecl _lib_long_number(const char *text, const char **end, int *range);
#else
#define _lib_take_long_double(b, value) _lib_take_double(b, (double)(value))
#define _lib_long_number _lib_number
#endif

#endif
