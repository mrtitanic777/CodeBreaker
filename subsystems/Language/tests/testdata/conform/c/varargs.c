/* Variadic functions: stdarg with a count, with a sentinel, with a format string, forwarding a va_list. */
#include <stdarg.h>
#include <stdio.h>

static int sum(int n, ...) {
    va_list ap;
    va_start(ap, n);
    int t = 0;
    for (int i = 0; i < n; i++) t += va_arg(ap, int);
    va_end(ap);
    return t;
}

static int count_until_zero(int first, ...) {
    va_list ap;
    va_start(ap, first);
    int n = 0;
    for (int v = first; v != 0; v = va_arg(ap, int)) n++;
    va_end(ap);
    return n;
}

static double average(int n, ...) {
    va_list ap;
    va_start(ap, n);
    double t = 0;
    for (int i = 0; i < n; i++) t += va_arg(ap, double);
    va_end(ap);
    return n ? t / n : 0;
}

static void vlog(const char *prefix, const char *fmt, va_list ap) {
    printf("[%s] ", prefix);
    vprintf(fmt, ap);
    printf("\n");
}

static void logf(const char *prefix, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(prefix, fmt, ap);
    va_end(ap);
}

int main(void) {
    printf("%d %d %d\n", sum(0), sum(1, 5), sum(4, 1, 2, 3, 4));
    printf("%d %d\n", count_until_zero(7, 8, 9, 0), count_until_zero(0));
    printf("%.2f\n", average(3, 1.0, 2.0, 4.5));
    logf("info", "%d items, %s, %c", 3, "ok", 'x');
    return 0;
}
