/* _ecvt _fcvt _gcvt: a double as text, digit by digit */
#include <stdlib.h>
#include "decimal.h"

#define MOST_DIGITS 349
static char text[MOST_DIGITS + 1];

/* Where the point stands before the number is rounded: 9.5 has one digit in front, also when it becomes 10. */
static int point_of(double value) {
    LARGE char all[MOST_DIGITS];
    int length;
    return _lib_digits(value, MOST_DIGITS, 0, all, MOST_DIGITS, &length);
}

/* The digits alone, with zeros behind them up to so many as were asked for. */
static char *digits(double value, int count, int after_point, int *point, int *is_negative) {
    int length, wanted;
    *is_negative = ((const unsigned char *)&value)[7] >> 7;
    *point = _lib_digits(value, count, after_point, text, MOST_DIGITS, &length);
    wanted = after_point || count <= 0 ? *point + count : count + *point - point_of(value);
    if (wanted > MOST_DIGITS) wanted = MOST_DIGITS;
    while (length < wanted) text[length++] = '0';
    text[length] = 0;
    return text;
}

char *__cdecl _ecvt(double value, int count, int *point, int *is_negative) { return digits(value, count, 0, point, is_negative); }
char *__cdecl _fcvt(double value, int count, int *point, int *is_negative) { return digits(value, count, 1, point, is_negative); }

/* 123.4 or 1.234e+005, without zeros at the end. The point is there if there was room for a digit behind it. */
char *__cdecl _gcvt(double value, int count, char *to) {
    LARGE char all[MOST_DIGITS];
    char *at = to;
    int length, i, point;
    const int before = point_of(value);
    if (((const unsigned char *)&value)[7] >> 7) *at++ = '-';
    point = _lib_digits(value, count, 0, all, MOST_DIGITS, &length);
    if (before < 0 || before > count) {
        int exponent = point - 1;
        *at++ = all[0];
        if (count > 1) *at++ = '.';
        for (i = 1; i < length; ++i) *at++ = all[i];
        *at++ = 'e';
        *at++ = (char)(exponent < 0 ? '-' : '+');
        if (exponent < 0) exponent = -exponent;
        *at++ = (char)('0' + exponent / 100);
        *at++ = (char)('0' + exponent / 10 % 10);
        *at++ = (char)('0' + exponent % 10);
    } else {
        if (point <= 0) *at++ = '0';
        for (i = 0; i < point; ++i) *at++ = (char)(i < length ? all[i] : '0');
        if (count > before) *at++ = '.';
        for (i = point; i < 0; ++i) *at++ = '0';
        for (i = point; i < length; ++i) *at++ = all[i];
    }
    *at = 0;
    return to;
}
