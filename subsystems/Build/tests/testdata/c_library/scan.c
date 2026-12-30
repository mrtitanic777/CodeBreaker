/* scanf: every kind of value from texts that have it, nearly have it or do not have it. */
#include <stdio.h>
#include <string.h>

static const char *const from[] = {"", "\n", "12", "-12 34", "+5x", "x", "0X1fg", "017", "089", "- 5", "1,2", "12345678901", "1.5", ".5", "5.", "-.5e2z", "1e", "1e+", "1e+5", "abc def", "  abc", "a", "]x", "a-b", "%5", "\n\t 7"};
static const char *const formats[] = {"%d", "%i", "%x", "%o", "%u", "%2d", " %d,%d", "%d%n", "%*d%d", "%hd", "%%%d", "%d %d"};
static const char *const floats[] = {"%f", "%3f", "%e%f", "%g,"};
static const char *const texts[] = {"%s", "%3s", "%s%s", "%c", "%3c", "%[abc]", "%[^b]", "%[]a]", "%[^]a]", "%[a-c]", "%[c-a]", "%[a-]", "%*s%s", "%2[a-z]%s", "%5[0-9.]", " %c%s"};

int main(void) {
    int i, f, k;
    for (i = 0; i < sizeof(from) / sizeof(from[0]); ++i) {
        printf("[%s]", from[i]);
        for (f = 0; f < sizeof(formats) / sizeof(formats[0]); ++f) {
            int a = -77, b = -78;
            const int n = sscanf(from[i], formats[f], &a, &b);
            printf(" %d:%d,%d", n, a, b);
        }
        printf("\n");
        for (f = 0; f < sizeof(floats) / sizeof(floats[0]); ++f) {
            float a = -77.0f, b = -78.0f;
            const int n = sscanf(from[i], floats[f], &a, &b);
            printf(" %d:%g,%g", n, a, b);
        }
        for (f = 0; f < sizeof(texts) / sizeof(texts[0]); ++f) {
            char a[20], b[20];
            int n;
            memset(a, '#', 20);
            memset(b, '#', 20);
            n = sscanf(from[i], texts[f], a, b);
            printf(" %d:", n);
            for (k = 0; k < 5; ++k) printf(a[k] < ' ' ? "<%d>" : "%c", a[k]);
            printf(",");
            for (k = 0; k < 4; ++k) printf(b[k] < ' ' ? "<%d>" : "%c", b[k]);
        }
        printf("\n");
    }
    {
        double d = 0;
        long l = 0;
        short h[2] = {0, 0};
        char name[20];
        void *p = 0;
        int day, year;
        printf("%d", sscanf("3.14159265358979 -70000 70000", "%lf%ld%hd", &d, &l, &h[0]));
        printf(" %.15g %ld %d %d\n", d, l, h[0], h[1]);
        printf("%d", sscanf("25 dec 1994", "%d%19s%d", &day, name, &year));
        printf(" %d %s %d\n", day, name, year);
        printf("%d", sscanf("0012FFAC", "%p", &p));
        printf(" %p\n", p);
    }
    return 0;
}
