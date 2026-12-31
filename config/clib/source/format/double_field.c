/* _lib_double_field: a double as printf writes it */
#include <string.h>
#include "../numbers/decimal.h"
#include "format.h"

#define MOST_DIGITS 770                 /* (no double has more that are not 0) */

/* What is no number has these for digits, and is rounded as they are: with two places behind the point an infinite one is 1.#J. So it was
   with Microsoft's, and programs' output was compared with it. */
static const char *no_number(double value) {
    ADDRESSED double kept;
    const unsigned long *half = (const unsigned long *)&kept;
    unsigned long top;
    kept = value;
    top = half[1] & 0xfffffUL;
    if ((half[1] & 0x7ff00000UL) != 0x7ff00000UL) return 0;
    if (top == 0 && half[0] == 0) return "1#INF";
    if (top == 0x80000UL && half[0] == 0 && (half[1] & 0x80000000UL)) return "1#IND";
    return top & 0x80000UL ? "1#QNAN" : "1#SNAN";
}

/* The digits of a number, or these characters. */
struct digits {
    struct decimal *number;             /* null: no number */
    char other[7];
    int length;
};

/* As _lib_digits. */
static int digits_of(double value, int count, int after_point, struct digits *digits) {
    const char *text = no_number(value);
    char *to = digits->other;
    int have, point;
    if (text == 0) {
        point = _lib_digits(digits->number, value, count, after_point, MOST_DIGITS);
        digits->length = digits->number->length;
        return point;
    }
    digits->number = 0;
    have = (int)strlen(text);
    if (after_point) ++count;
    if (count < 0) count = 0;
    strcpy(to, text);
    if (count < have) {
        if (to[count] >= '5' && count > 0) ++to[count - 1];
        have = count;
    }
    digits->length = have;
    return 1;
}

static void send_digits(struct sink *sink, const struct digits *digits, int from, int count) {
    for (; count > 0; --count, ++from) {
        if (digits->number != 0) _lib_send(sink, _lib_digit(digits->number, from));
        else _lib_send(sink, (char)(from >= 0 && from < digits->length ? digits->other[from] : '0'));
    }
}

void __cdecl _lib_double_field(struct sink *sink, const struct conversion *c, va_list *more) {
    const double value = c->size == 'L' ? (double)va_arg(*more, long double) : va_arg(*more, double);
    DECIMAL(number);
    ADDRESSED struct digits digits;
    const char *sign = ((const unsigned char *)&value)[7] >> 7 ? "-" : c->plus ? "+" : c->blank ? " " : "";
    char letter = (char)(c->letter | 0x20);
    int precision = c->precision < 0 ? 6 : c->precision, length, point, whole, blanks, has_point;
    digits.number = number;
    if (letter == 'g') {
        /* e or f, by the size of the number once it is rounded; and no zeros at the end */
        if (precision == 0) precision = 1;
        point = digits_of(value, precision, 0, &digits);
        length = digits.length;
        if (length == 0) point = 1;                     /* (0) */
        if (point < -3 || point > precision) {
            letter = 'e';
            --precision;
            if (!c->mark && precision > length - 1) precision = length - 1;
        } else {
            letter = 'f';
            precision -= point;
            if (!c->mark && precision > length - point) precision = length - point;
        }
        if (precision < 0) precision = 0;
    } else {
        point = digits_of(value, letter == 'e' ? precision + 1 : precision, letter == 'f', &digits);
        length = digits.length;
        if (length == 0) point = 1;
    }
    has_point = precision > 0 || c->mark;
    whole = letter == 'e' || point <= 0 ? 1 : point;
    blanks = c->width - (int)strlen(sign) - whole - has_point - precision - (letter == 'e' ? 5 : 0);
    if (!c->left && !c->zeros) _lib_send_many(sink, ' ', blanks);
    if (*sign != 0) _lib_send(sink, *sign);
    if (!c->left && c->zeros) _lib_send_many(sink, '0', blanks);
    if (letter == 'e') {
        int exponent = point - 1;
        send_digits(sink, &digits, 0, 1);
        if (has_point) _lib_send(sink, '.');
        send_digits(sink, &digits, 1, precision);
        _lib_send(sink, (char)(c->letter == 'E' || c->letter == 'G' ? 'E' : 'e'));
        _lib_send(sink, (char)(exponent < 0 ? '-' : '+'));
        if (exponent < 0) exponent = -exponent;
        _lib_send(sink, (char)('0' + exponent / 100));
        _lib_send(sink, (char)('0' + exponent / 10 % 10));
        _lib_send(sink, (char)('0' + exponent % 10));
    } else {
        if (point > 0) send_digits(sink, &digits, 0, point);
        else _lib_send(sink, '0');
        if (has_point) _lib_send(sink, '.');
        send_digits(sink, &digits, point, precision);
    }
    if (c->left) _lib_send_many(sink, ' ', blanks);
}
