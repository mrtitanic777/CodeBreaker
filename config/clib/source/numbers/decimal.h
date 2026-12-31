/* decimal.h -- a number with all its decimal digits, from a double and to one. */
#ifndef DECIMAL_H
#define DECIMAL_H

#include "../library.h"

/* Four digits in each word, the highest first; `point` words of them stand before the decimal point (also less than none, or
   more than there are). The longest double has 767 digits. */
#define MOST_WORDS 200
struct decimal {
    int count, point;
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

/* `d` becomes the digits of `value`, which is finite; its sign does not count. Rounded, a half upwards, to `count` digits, or if
   `after_point` to so many behind the point, and to no more than `room`. `length` counts them without the zeros at the end.
   The point stands before the digit of the number given back: 1 for 3.14, 0 for 0.314, -1 for 0.0314. */
int __cdecl _lib_digits(struct decimal *d, double value, int count, int after_point, int room);
/* The digit of that number, from 0 on: '0' behind the last one, and before the first. */
char __cdecl _lib_digit(const struct decimal *d, int number);

/* The double nearest to 0.DIGITS times 10 to the `exponent`, of two the even one. The first digit is not 0; a point among them is passed over. `range` becomes 1 if it
   is too large (then it is HUGE_VAL), -1 if it is too small. */
double __cdecl _lib_nearest(const char *digits, int length, long exponent, int *range);

/* The number a text begins with, as strtod; `end` is where it ends, `text` itself if there is none. */
double __cdecl _lib_number(const char *text, const char **end, int *range);

#endif
