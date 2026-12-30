/* decimal.h -- a number with all its decimal digits, from a double and to one. */
#ifndef DECIMAL_H
#define DECIMAL_H

#include "../library.h"

/* Four digits in each word, the highest first; `point` words of them stand before the decimal point (also less than none, or
   more than there are). The longest double has 767 digits. */
#define MOST_WORDS 200
struct decimal {
    int count, point;
    unsigned short words[MOST_WORDS];
};

/* `d` times 2 to the `bits`, or by it; up to 13 at once. What has no room at the end leaves a 1 there. */
void __cdecl _lib_multiply(struct decimal *d, int bits);
void __cdecl _lib_divide(struct decimal *d, int bits);

/* The digits of `value`, which is finite; its sign does not count. Rounded, a half upwards, to `count` digits, or if
   `after_point` to so many behind the point. At most `room` digits come to `to`, without zeros behind the last other digit;
   `length` is how many. The point stands before the digit of the number given back: 1 for 3.14, 0 for 0.314, -1 for 0.0314. */
int __cdecl _lib_digits(double value, int count, int after_point, char *to, int room, int *length);

/* The double nearest to 0.DIGITS times 10 to the `exponent`, of two the even one. The first digit is not 0. `range` becomes 1 if it
   is too large (then it is HUGE_VAL), -1 if it is too small. */
double __cdecl _lib_nearest(const char *digits, int length, long exponent, int *range);

/* The number a text begins with, as strtod; `end` is where it ends, `text` itself if there is none. */
double __cdecl _lib_number(const char *text, const char **end, int *range);

#endif
