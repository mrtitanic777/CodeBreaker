/* Integer widths, signedness, overflow and division in C: fixed-width types, unsigned wraparound, conversions, truncating division, shifts, promotions. */
#include <stdio.h>
#include <stdint.h>

int main(void) {
    uint8_t b = 250;
    b += 10;
    int8_t sb = (int8_t)200;
    uint16_t us = (uint16_t)70000;
    uint32_t u = 0;
    u--;
    uint64_t big = 0;
    big--;
    printf("%u %d %u %u %llu\n", b, sb, us, u, (unsigned long long)big);
    int32_t i = (int32_t)3000000000u;
    printf("%d\n", i);
    uint32_t wrap = 4000000000u + 500000000u;
    printf("%u\n", wrap);
    int32_t m1 = -1;
    printf("%u %d\n", (uint32_t)m1, (int)(uint8_t)m1);
    printf("%d %d %d %d\n", 7 / 2, -7 / 2, 7 / -2, -7 / -2);
    printf("%d %d %d %d\n", 7 % 3, -7 % 3, 7 % -3, -7 % -3);
    printf("%u %u\n", 4000000000u / 3, 4000000000u % 7);
    printf("%d %u %d\n", -16 >> 2, 0xF0000000u >> 28, 1 << 20);
    int64_t l = (int64_t)1 << 40;
    printf("%lld\n", (long long)l);
    int16_t s = 32767;
    s = (int16_t)(s + 1);
    printf("%d\n", s);
    printf("%d\n", (int8_t)127 + (int8_t)1);
    unsigned char c = 200;
    printf("%d %d\n", c + c, (unsigned char)(c + c));
    printf("%d\n", (unsigned)-1 > 0);
    printf("%d\n", -1 < 0u);
    printf("%d %d\n", 5 & 3, 5 ^ 3 | 8);
    printf("%u\n", (unsigned)~0u >> 1);
    return 0;
}
