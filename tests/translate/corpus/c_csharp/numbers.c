/* numbers: integer widths, wrapping, shifts, division and remainder of negatives, unsigned arithmetic, hex and character output, a struct. */
#include <stdio.h>

struct point {
    int x;
    int y;
};

static int dot(struct point a, struct point b) { return a.x * b.x + a.y * b.y; }

int main(void) {
    unsigned int u = 4000000000u;
    u += 500000000u;
    printf("%u\n", u);
    int big = 2147483647;
    big += 1;
    printf("%d\n", big);
    long long wide = 9223372036854775807LL;
    wide++;
    printf("%lld\n", wide);
    printf("%d %d %d\n", -17 / 5, -17 % 5, -17 >> 2);
    unsigned char c = 250;
    c += 10;
    printf("%d\n", c);
    short s = 32767;
    s++;
    printf("%d\n", s);
    printf("%x %X\n", 255, 48879);
    char ch = 'a';
    ch += 2;
    printf("%c%c\n", ch, ch + 1);
    struct point p, q;
    p.x = 3; p.y = 4;
    q.x = 5; q.y = 6;
    printf("%d\n", dot(p, q));
    unsigned int h = 17;
    int i;
    for (i = 0; i < 10; i++) h = h * 31u + (unsigned)i;
    printf("%u\n", h);
    return 0;
}
