/* The Bessel functions with a long double. (14 digits: the logarithm and the sine of the emulator that runs this have no more than a double has.) */
#include <math.h>
#include <stdio.h>

int main(void) {
    static const double x[] = {0.0005, 0.5, 1, 2.5, 7.75, 12, 24.875, 25, 40, 1000};
    static const int n[] = {2, 5, 30, -3};
    int i, k;
    for (i = 0; i < (int)(sizeof(x) / sizeof(x[0])); ++i) {
        const long double at = x[i];
        printf("%g: %.14Lg %.14Lg %.14Lg %.14Lg\n", x[i], _j0l(at), _j1l(at), _y0l(at), _y1l(at));
        for (k = 0; k < (int)(sizeof(n) / sizeof(n[0])); ++k) printf(" %d: %.14Lg %.14Lg\n", n[k], _jnl(n[k], at), _ynl(n[k], at));
    }
    return 0;
}
