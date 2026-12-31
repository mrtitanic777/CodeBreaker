/* math.h, bit for bit. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* (which "not a number" it is, and the sign of 0, are not compared) */
static void show(double value) {
    unsigned long bits[2];
    memcpy(bits, &value, 8);
    if ((bits[1] & 0x7ff00000) == 0x7ff00000 && ((bits[1] & 0xfffff) | bits[0]) != 0) printf(" none");
    else printf(" %lx.%lx", value == 0 ? 0 : bits[1], bits[0]);
    if (errno != 0) printf("!%d", errno);
    errno = 0;
}

static const unsigned long odd[][2] = {
    {0, 0},          {0, 0x80000000},          {0, 0x3ff00000},          {0, 0xbff00000},          {0, 0x3fe00000},          {0, 0x40000000}, {0, 0xc0000000}, {0, 0x7ff00000},
    {0, 0xfff00000}, {1, 0x7ff80000},          {1, 0x7ff00000},          {0xffffffff, 0x7fefffff}, {0, 0x43f00000},          {0, 0x7e000000}, {0, 0x40862000}, {0x54442d18, 0x400921fb},
    {0, 0xc0862000}, {0x54442d18, 0x3ff921fb}, {0, 0x40874000},          {0, 0x40080000},          {0x55555555, 0x3fd55555}, {0, 0xbfe00000}, {0, 0x40590000}, {0, 0x3cb00000},
    {0, 0x41e00000}, {1, 0},                   {0, 0x00100000}};
#define ODD (int)(sizeof odd / sizeof odd[0])
#define NEAR_0 25                       /* from here on: where 2.0 rounds a quotient that is nearly nothing the other way */

static double odd_one(int i) {
    double value;
    memcpy(&value, odd[i], 8);
    return value;
}

static unsigned long seed = 1;
static double chance(double range) {
    seed = seed * 1103515245 + 12345;
    return ((double)(seed >> 1) / 2147483648.0 - 0.5) * range;
}

typedef double(__cdecl *function)(double);
static const struct {
    const char *name;
    function f;
    double range;                       /* 0: only numbers above 0 */
} functions[] = {{"sin", sin, 40},   {"cos", cos, 1200}, {"tan", tan, 40},   {"atan", atan, 40},   {"exp", exp, 1200},   {"log", log, 0},      {"log10", log10, 0},   {"sqrt", sqrt, 0},
                 {"asin", asin, 2},  {"acos", acos, 2},  {"sinh", sinh, 40}, {"cosh", cosh, 1200}, {"tanh", tanh, 4},    {"floor", floor, 40}, {"ceil", ceil, 40},    {"fabs", fabs, 40}};

int main(void) {
    int i, k, exponent;
    double whole, x, y;
    for (i = 0; i < 16; ++i) {
        printf("%s", functions[i].name);
        for (k = 0; k < ODD; ++k) show((*functions[i].f)(odd_one(k)));
        printf("\n ");
        for (k = 0; k < 24; ++k) show((*functions[i].f)(functions[i].range == 0 ? fabs(chance(k < 12 ? 4 : 1e9)) : chance(k < 8 ? 2 : functions[i].range)));
        printf("\n");
    }
    for (i = 0; i < NEAR_0; ++i) {
        printf("%d pow", i);
        for (k = 0; k < NEAR_0; ++k) show(pow(odd_one(i), odd_one(k)));
        printf("\n%d atan2", i);
        for (k = 0; k < NEAR_0; ++k) show(atan2(odd_one(i), odd_one(k)));
        printf("\n%d fmod", i);
        for (k = 0; k < NEAR_0; ++k) show(fmod(odd_one(i), odd_one(k)));
        printf("\n");
    }
    for (i = 0; i < 30; ++i) {
        x = chance(40);
        y = chance(40);
        printf("two");
        show(pow(fabs(x), y));
        show(pow(x, floor(y)));
        show(atan2(x, y));
        show(fmod(x * 1000, y));
        printf("\n");
    }
    for (i = 0; i < ODD; ++i) {
        exponent = 77;
        printf("parts");
        show(frexp(odd_one(i), &exponent));
        printf(" %d", exponent);
        show(modf(odd_one(i), &whole));
        show(whole);
        for (k = -2100; k <= 2100; k += 263) show(ldexp(odd_one(i), k));
        printf("\n");
    }
    return 0;
}
