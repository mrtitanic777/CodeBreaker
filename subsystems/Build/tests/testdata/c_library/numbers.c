/* Whole numbers and numbers with a point, from text and to it. */
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "show.h"

static void hex(double v) {
    static const char digits[] = "0123456789abcdef";
    const unsigned char *p = (const unsigned char *)&v;
    char t[18];
    int i;
    for (i = 0; i < 8; ++i) {
        t[2 * i] = digits[p[7 - i] >> 4];
        t[2 * i + 1] = digits[p[7 - i] & 15];
    }
    t[16] = ' ';
    t[17] = 0;
    text(t);
}

static void code(void) {
    number(errno);
    errno = 0;
}

static void whole(void) {
    static const char *const from[] = {"", "0", "12", " -12x", "+7", "- 7", "--7", "0x1F", "017", "089", "zz", "Zz9", "2147483647", "2147483648",
                                       "4294967295", "4294967296", "-1", "99999999999999999999", "\t\n\v\f\r 5", "1 2", "1.5", "+", "0b1", "-0x10"};
    static const int bases[] = {0, 2, 8, 10, 16, 36, 1, 37};
    int i, k;
    for (i = 0; i < sizeof(from) / sizeof(from[0]); ++i) {
        char *end;
        bytes(from[i], strlen(from[i]));
        number(atoi(from[i]));
        number(atol(from[i]));
        code();
        for (k = 0; k < 8; ++k) {
            end = 0;
            number(strtol(from[i], &end, bases[k]));
            number(end - (char *)from[i]);
            code();
            end = 0;
            number((long)strtoul(from[i], &end, bases[k]));
            number(end - (char *)from[i]);
            code();
        }
        line();
    }
}

static void to_text(void) {
    static const long from[] = {0, 1, -1, 10, 255, -255, 32767, -32768, LONG_MAX, LONG_MIN};
    char to[40];
    int i, base;
    for (i = 0; i < 10; ++i)
        for (base = 2; base <= 36; base += base == 2 ? 6 : base == 8 ? 2 : base == 10 ? 6 : 20) {
            text(_ltoa(from[i], to, base));
            text(" ");
            text(_itoa((int)from[i], to, base));
            text(" ");
            text(_ultoa(from[i], to, base));
            text(i % 5 == 4 ? "\n" : " ");
        }
    line();
}

static void others(void) {
    static const int by[] = {0, 1, 5, 31, 32, 33, -1};
    int i, k;
    for (i = -7; i <= 7; ++i)
        for (k = -3; k <= 3; ++k) {
            div_t d;
            ldiv_t l;
            if (k == 0) continue;
            d = div(i, k);
            l = ldiv(i * 100000L, k);
            number(d.quot);
            number(d.rem);
            number(l.quot);
            number(l.rem);
        }
    line();
    number(abs(-5));
    number(abs(INT_MIN) == INT_MIN);
    number(labs(-70000L));
    for (i = 0; i < 7; ++i) {
        number(_rotl(0x80000003u, by[i]));
        number(_rotr(0x80000003u, by[i]));
        number(_lrotl(0x12345678ul, by[i]));
        number(_lrotr(0x12345678ul, by[i]));
    }
    line();
    for (i = 0; i < 5; ++i) number(rand());
    srand(42);
    for (i = 0; i < 200; ++i) number(rand());
    srand(0);
    number(rand());
    line();
    {
        char to[8] = "-------";
        _swab("abcdefg", to, 5);
        text(to);
        _swab("abcdefg", to, 0);
        _swab("abcdefg", to, -3);
        text(to);
    }
    line();
}

static void points(void) {
    static const char *const from[] = {
        "0", "-0", "1", ".5", "5.", ".", "", "-", "e5", "1e", "1e+", "1e5", "1E-5", "1d3", "1D+3", " \t-12.75abc", "+3.25", "1e308", "1.7976931348623157e308", "1.7976931348623158e308",
        "2.2250738585072014e-308", "0.1", "0.2", "0.3", "123456789012345678901234567890", "9007199254740993", "9007199254740992.99999999999999999999",
        "0.000000000000000000000000000000000000000000001", "1.5e-45", "3.14159265358979323846", "2.718281828459045", "1e22", "1e23", "8.5e-3", "1..2", "1.2.3", "0x10", "inf", "00012.5",
        "1e0000000000000000005", "0e999999999999", "100000000000000000000000000000000000000000000000000000000000e-59"};
    int i;
    for (i = 0; i < sizeof(from) / sizeof(from[0]); ++i) {
        char *end;
        const double v = strtod(from[i], &end);
        bytes(from[i], strlen(from[i]));
        text(" ");
        hex(v);
        number(end - (char *)from[i]);
        code();
        text(" ");
        hex(atof(from[i]));
        line();
    }
}

static void digits(void) {
    static const double from[] = {0, 1, -1, 0.5, 1.5, 2.5, 0.25, 0.125, 9.5, 99.5, 0.05, 0.1, 3.14159265358979, 123456.789, 1e10, 1e15, 1e-5, 1.25e-7, 999999.5, 1e100, 1e-100, 65535, 0.0001};
    int i, count, point, sign;
    char to[60];
    for (i = 0; i < sizeof(from) / sizeof(from[0]); ++i) {
        for (count = 1; count < 13; count += count < 3 ? 1 : 3) {
            text(" ");
            text(_ecvt(from[i], count, &point, &sign));
            number(point);
            number(sign != 0);
            if (from[i] < 1e50) {
                text(" ");
                text(_fcvt(from[i], count - 1, &point, &sign));
                number(point);
            }
            text(" ");
            text(_gcvt(from[i], count, to));
        }
        line();
    }
}

int main(void) {
    whole();
    to_text();
    others();
    points();
    digits();
    return 0;
}
