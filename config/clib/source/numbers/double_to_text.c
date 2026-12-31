/* _ecvt _fcvt _gcvt: a double as text, digit by digit */
#include <stdlib.h>
#include "decimal.h"

#define MOST_DIGITS 349
static char text[MOST_DIGITS + 1];

/* The digits alone, with zeros behind them up to so many as were asked for. */
static char *digits(double value, int count, int after_point, int *point, int *is_negative) {
    DECIMAL(d);
    ADDRESSED struct binary b;
    int length = 0, wanted;
    _lib_take_double(&b, value);
    *is_negative = b.is_negative;
    *point = _lib_digits(d, &b, count, after_point, MOST_DIGITS);
    wanted = after_point || count <= 0 ? *point + count : count + *point - d->before;            /* (9.5 has one digit in front, also when it becomes 10) */
    if (wanted > MOST_DIGITS) wanted = MOST_DIGITS;
    for (; length < d->length || length < wanted; ++length) text[length] = _lib_digit(d, length);
    text[length] = 0;
    return text;
}

char *__cdecl _ecvt(double value, int count, int *point, int *is_negative) { return digits(value, count, 0, point, is_negative); }
char *__cdecl _fcvt(double value, int count, int *point, int *is_negative) { return digits(value, count, 1, point, is_negative); }

/* 123.4 or 1.234e+005, without zeros at the end. The point is there if there was room for a digit behind it. */
char *__cdecl _gcvt(double value, int count, char *to) {
    DECIMAL(d);
    ADDRESSED struct binary b;
    char *at = to;
    int i, point, before;
    _lib_take_double(&b, value);
    point = _lib_digits(d, &b, count, 0, MOST_DIGITS);
    before = d->before;
    if (b.is_negative) *at++ = '-';
    if (before < 0 || before > count) {
        int exponent = point - 1;
        *at++ = _lib_digit(d, 0);
        if (count > 1) *at++ = '.';
        for (i = 1; i < d->length; ++i) *at++ = _lib_digit(d, i);
        *at++ = 'e';
        *at++ = (char)(exponent < 0 ? '-' : '+');
        if (exponent < 0) exponent = -exponent;
        *at++ = (char)('0' + exponent / 100);
        *at++ = (char)('0' + exponent / 10 % 10);
        *at++ = (char)('0' + exponent % 10);
    } else {
        if (point <= 0) *at++ = '0';
        for (i = 0; i < point; ++i) *at++ = _lib_digit(d, i);
        if (count > before) *at++ = '.';
        for (i = point; i < 0; ++i) *at++ = '0';
        for (i = point; i < d->length; ++i) *at++ = _lib_digit(d, i);
    }
    *at = 0;
    return to;
}
