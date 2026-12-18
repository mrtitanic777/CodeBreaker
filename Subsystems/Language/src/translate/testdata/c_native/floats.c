#include <stdio.h>
#include <math.h>

static double average(const double *v, int n) {
    double s = 0;
    for (int i = 0; i < n; i++) s += v[i];
    return s / n;
}

int main(void) {
    double v[4] = {1.5, 2.5, 3.25, 4.75};
    printf("%.2f\n", average(v, 4));
    float f = 1.0f / 3.0f;
    printf("%f %.3f\n", f, (double)f);
    double d = 22.0 / 7.0;
    printf("%f %e %g\n", d, d, d);
    printf("%.0f %.1f %8.3f|%-8.2f|\n", 3.5, 0.05, d, d);
    printf("%d %d %d\n", (int)3.99, (int)-3.99, (int)(d * 100));
    printf("%.4f %.4f %.4f\n", sqrt(2.0), pow(2.0, 10), fabs(-3.5));
    printf("%.1f %.1f\n", floor(2.7), ceil(2.1));
    double acc = 0;
    for (int i = 1; i <= 10; i++) acc += 1.0 / i;
    printf("%.6f\n", acc);
    long long big = (long long)1e12;
    printf("%lld\n", big);
    return 0;
}
