/* Enums and floating point in C: constants with explicit values, enum arithmetic, printing doubles and floats, casts to int, division by zero, NaN. */
#include <stdio.h>
#include <math.h>

enum Color { RED, GREEN = 5, BLUE, ALPHA = BLUE + 10 };

static const char *name(enum Color c) {
    switch (c) {
        case RED: return "red";
        case GREEN: return "green";
        case BLUE: return "blue";
        default: return "other";
    }
}

int main(void) {
    printf("%d %d %d %d\n", RED, GREEN, BLUE, ALPHA);
    enum Color c = GREEN;
    c = (enum Color)(c + 1);
    printf("%s %s %s\n", name(c), name(RED), name(ALPHA));
    double d = 0.5;
    printf("%f %.3f %g %g\n", d, 2.0 / 3, 100.0, 2.5e10);
    printf("%g %g\n", 0.1 + 0.2, 1.0 / 3);
    float f = 1.5f;
    printf("%.1f %.2f\n", f, f * 2.25f);
    printf("%d %d\n", (int)3.99, (int)-3.99);
    volatile double zero = 0.0;
    printf("%f %f\n", 1 / zero, -1 / zero);
    printf("%d %d\n", zero / zero == zero / zero, zero / zero != zero / zero);
    printf("%.1f %.1f %.1f\n", sqrt(16.0), floor(-2.5), round(2.5));
    printf("%.4f\n", (double)7 / 2);
    return 0;
}
