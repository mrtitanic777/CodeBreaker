#include <stdio.h>
#include <stdint.h>

int main(void) {
    int8_t a = 127;
    a = (int8_t)(a + 1);
    uint8_t b = 250;
    b = (uint8_t)(b + 10);
    int16_t c = -32768;
    c = (int16_t)(c - 1);
    uint16_t d = 65535;
    d++;
    int32_t e = 2147483647;
    e = (int32_t)((uint32_t)e + 1u);
    uint32_t f = 0;
    f = f - 1;
    int64_t g = 9223372036854775807LL;
    g = (int64_t)((uint64_t)g + 1ULL);
    uint64_t h = 1;
    h = h << 63;
    printf("%d %d %d %d %d\n", a, b, c, d, e);
    printf("%u %lld %llu\n", f, g, h);
    printf("%x %X %o %08x\n", 255u, 255u, 8u, 48879u);
    printf("%5d|%-5d|%05d|%+d\n", 42, 42, 42, 42);
    printf("%c%c%c\n", 'a', 'b' + 1, 99);
    int x = -17;
    printf("%d %d %d %d\n", x / 5, x % 5, x >> 2, (int)((unsigned)x >> 28));
    unsigned u = 7;
    printf("%u %u %d\n", u << 3, u * 3000000000u, (int)(u & 5) | 8);
    char ch = 'A';
    ch += 2;
    printf("%c %d\n", ch, ch);
    long l = -5;
    printf("%ld %lu\n", l, (unsigned long)l);
    int cmp = (x < 0) + (x > 0) * 2 + (x == -17) * 4;
    printf("%d %d\n", cmp, !x);
    return cmp & 0;
}
