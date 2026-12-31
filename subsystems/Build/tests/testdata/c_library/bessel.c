/* The Bessel functions: with 12 digits, for the last ones of Microsoft's are not right; and what is wrong. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

int __cdecl _matherr(struct _exception *what) {
    printf("{%d %g}", what->type, what->arg1);
    return 0;
}

int main(void) {
    static const double x[] = {1e-300, 1e-20, 1e-8, 0.001, 0.5, 1, 3, 5, 8, 12, 24.9, 25.1, 50, 100, 1000, 12345.678, 1e6, -1, -8.5, -30};
    static const int n[] = {0, 1, 2, 3, 10, 30, 100, -1, -2};
    int i, k;
    for (i = 0; i < (int)(sizeof(x) / sizeof(x[0])); ++i) {
        printf("%g: %.11e %.11e", x[i], _j0(x[i]), _j1(x[i]));
        if (x[i] > 0) printf(" %.11e %.11e", _y0(x[i]), _y1(x[i]));
        printf("\n");
        for (k = 0; k < (int)(sizeof(n) / sizeof(n[0])); ++k) {
            printf(" %d: %.11e", n[k], _jn(n[k], x[i]));
            if (x[i] > 1e-3) printf(" %.11e", _yn(n[k], x[i]));
            printf("\n");
        }
    }
    printf("%g %g %g %g\n", _j0(0.0), _j1(0.0), _jn(0, 0.0), _jn(5, 0.0));
    errno = 0;
    k = _y0(-2.0) != 0;
    printf(" %d %d\n", k, errno);
    return 0;
}
