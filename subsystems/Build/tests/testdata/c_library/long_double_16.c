/* 16 bits: long double, which has 80 bits: from a text and back, and the functions of math.h for it. */
#include <errno.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static void bits(long double x) {
    const unsigned *w = (const unsigned *)&x;
    printf("%04x %04x%04x%04x%04x ", w[4], w[3], w[2], w[1], w[0]);
}

static void texts(void) {
    static const char *const all[] = {"0.1", "1", "3.14159265358979323846264338327950288", "18446744073709551615", "18446744073709551616.5", "9223372036854775808.5", "-2.4e10", "0.00001234567890123456789",
        "1e308", "1.7976931348623159e308", "1e1000", "9.99999999e999", "9.9e-1000", "-1e4000", "1.18973149535723176502e4932", "3.4e-4932", "12.75xyz", "none"};
    static char out[300];
    int i;
    for (i = 0; i < sizeof all / sizeof *all; ++i) {
        long double x, y = 7;
        char *end;
        int n;
        errno = 0;
        x = _strtold(all[i], &end);
        printf("%s: %d %s ", all[i], errno, end);
        bits(x);
        errno = 0;
        n = sscanf(all[i], "%Lf", &y);
        printf("%d %d %d %d\n", x == _atold(all[i]), errno, n, x == y);
        sprintf(out, "[%Le] [%Lg] [%20.10Le] [%-22.0LE] [%.18Lg] [%022.3Lg]", x, x, x, x, x, x);
        printf("  %s\n", out);
    }
    bits(_strtold("1e5000", 0)), bits(_strtold("-1e99999999", 0)), bits(_strtold("1e-5000", 0));
    printf("%.3Lf %10.2Lf|%-10.1Lf|%+.0Lf %d\n", _atold("1234.5678"), _atold("-0.005001"), _atold("99.96"), _atold("2.51"), LDBL_DIG);
}

/* (errno is of the function named there) */
static void say(const char *name, long double x) {
    printf(" %s %.12Lg", name, x);
    if (errno != 0) printf(" (%d)", errno);
    errno = 0;
}
#define SAY(f, x) say(#f, f(x))

static void functions(void) {
    static const char *const all[] = {"0", "1", "-1", "0.5", "-0.3", "1.5", "2.75", "-3", "10", "100.25", "1e-20", "1e8", "11355", "-11400"}, *const powers[] = {"1", "0.5", "-0.3", "2.75", "-3"};
    int i, k;
    for (i = 0; i < sizeof all / sizeof *all; ++i) {
        const long double x = _atold(all[i]);
        long double whole;
        printf("%s:", all[i]);
        SAY(sinl, x), SAY(cosl, x), SAY(atanl, x), SAY(expl, x), SAY(sinhl, x), SAY(coshl, x), SAY(tanhl, x);
        if (x < 1000 && x > -1000) SAY(tanl, x);
        if (x >= -1 && x <= 1) SAY(asinl, x), SAY(acosl, x);
        if (x > 0) SAY(logl, x), SAY(log10l, x), SAY(sqrtl, x);
        printf("\n  ");
        SAY(floorl, x), say("ceill", ceill(x) + 0), SAY(fabsl, x);
        say("modfl", modfl(x, &whole));
        say("", whole + 0);
        say("frexpl", frexpl(x, &k));
        printf(" %d", k);
        say("ldexpl", ldexpl(x, 1000)), say("", ldexpl(x, -1000)), say("", ldexpl(x, 16383));
        printf("\n  ");
        for (k = 0; k < 5; ++k) {
            const long double y = _atold(powers[k]);
            if (x > 0) say("powl", powl(x, y));
            say("atan2l", atan2l(x, y)), say("fmodl", fmodl(x, y));
        }
        printf("\n");
    }
}

int __cdecl _matherrl(struct _exceptionl *what) {
    printf(" <%d %s %Lg", what->type, what->name, what->arg1);
    if (what->name[0] == 'p') printf(" %Lg", what->arg2);        /* (powl: the others have one argument) */
    printf(" %Lg>", what->retval);
    if (what->type == _SING) return 0;
    what->retval = 5;
    return 1;
}

static void errors(void) {
    const long double none = _atold("0"), below = _atold("-2"), large = _atold("1e3000");
    SAY(sqrtl, below), SAY(logl, none), SAY(log10l, below), SAY(asinl, below), SAY(acosl, below), SAY(sinl, large), SAY(tanl, large);
    say("powl", powl(below, _atold("0.5"))), say("powl", powl(none, below));
    printf("\n");
}

int main(void) {
    texts();
    functions();
    errors();
    return 0;
}
