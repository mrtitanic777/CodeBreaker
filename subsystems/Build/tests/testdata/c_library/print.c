/* printf: many formats with many values. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const flags[] = {"", "-", "0", "+", " ", "#", "-0", "+0", "#0", "+ ", "-#+"};
static const char *const sizes[] = {"", "5", "12", ".0", ".1", ".3", "8.0", "8.5", "4.10", "10.2"};

static void formats(const char *letters, int kind, const void *values, int count) {
    int f, s, v;
    const char *l;
    char format[20], to[600];
    for (l = letters; *l != 0; ++l)
        for (f = 0; f < 11; ++f) {
            for (s = 0; s < 10; ++s)
                for (v = 0; v < count; ++v) {
                    int n;
                    if (kind == 3 && (*l | 0x20) == 'g' && strchr(flags[f], '#') != 0 && v == 0) continue;    /* (see print_exact.c) */
                    sprintf(format, "%%%s%s%s%c", flags[f], sizes[s], kind == 1 ? "l" : kind == 2 ? "h" : "", *l);
                    if (kind == 1) n = sprintf(to, format, ((const long *)values)[v]);
                    else if (kind == 3) n = sprintf(to, format, ((const double *)values)[v]);
                    else if (kind == 4) n = sprintf(to, format, ((const char *const *)values)[v]);
                    else n = sprintf(to, format, ((const int *)values)[v]);
                    if (n != (int)strlen(to)) printf("?%d", n);
                    printf("%s|", to);
                }
            printf("  %s%c\n", flags[f], *l);
        }
}

int main(void) {
    static const int ints[] = {0, 1, -1, 42, 65535, -32768, 2147483647, (int)0x80000000};
    static const long longs[] = {0, 7, -100000L};
    static const double doubles[] = {0, 1, -1, 0.5, 1.5, 2.5, 9.996, 0.0009995, 0.00009995, 123456.789, 999999.5, 1e15, 1.25e-7, 1e22, 3.0517578125e-05};
    static const char *const strings[] = {"", "a", "abcdefgh"};
    long l = -1;
    short h = -1;
    int n = -1, i;
    char to[50];
    printf("[%#p] [%#12p] [%p] [%#p]\n", (void *)0, (void *)0, (void *)0, (void *)16);
    formats("dixXou", 0, ints, 8);
    formats("ld" + 1, 1, longs, 3);
    formats("dux", 2, ints, 8);
    formats("feEgG", 3, doubles, 15);
    formats("s", 4, strings, 3);
    printf("%c%5c%-5c|%05c|\n", 'a', 'b', 'c', 'd');
    printf("%p %8p %#p %-12p|\n", (void *)0x12ab, (void *)0, (void *)0x12ab, (void *)-1);
    printf("%*d|%-*d|%*d|%.*d|%.*d|%.*s|\n", 5, 1, 5, 2, -5, 3, 4, 4, -4, 5, 2, "xyz");
    printf("%%|%5%|%y|%\n");
    printf("abc%n%hn%lndef", &n, &h, &l);
    printf("%d %d %ld\n", n, h, l);
    printf("%s %.3s %10s|\n", (char *)0, (char *)0, (char *)0);
    printf("%S %ls %C %.2S\n", L"wide", L"too", L'c', L"wide");
    printf("%I64d %I64u %I64x %I64o\n", (__int64)-1234567890123456789, (__int64)-1, (__int64)0x123456789abcdef, (__int64)1 << 62);
    printf("%.20d|%+.0d|%#.0x|%#.3o|%#o|%hhd|\n", 5, 0, 0, 8, 8, 300);
    n = _snprintf(to, 5, "%d", 1234);
    printf("%d %s ", n, to);
    memset(to, '#', 10);
    n = _snprintf(to, 5, "%d", 12345);
    printf("%d %.7s ", n, to);
    memset(to, '#', 10);
    n = _snprintf(to, 5, "%d", 123456);
    printf("%d %.7s\n", n, to);
    for (i = 0; i < 5; ++i) {
        static const unsigned long halves[5][2] = {{0, 0x7ff00000}, {0, 0xfff00000}, {0, 0xfff80000}, {0, 0x7ff80000}, {1, 0x7ff80000}};
        double d;
        memcpy(&d, halves[i], 8);
        printf("%f|%.0f|%.1f|%.2f|%.3f|%.4f|%.5f|%e|%.2e|%g|%.2g|%12.3f|%-12f|%012f|%+f\n", d, d, d, d, d, d, d, d, d, d, d, d, d, d, d);
    }
    return 0;
}
