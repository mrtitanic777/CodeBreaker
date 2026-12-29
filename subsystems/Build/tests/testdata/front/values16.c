/* What only the 16-bit hand-over had to learn: floating numbers, records as values, bit fields with a value, huge pointers, switches on longs. */
unsigned results[120];
#define result ((long *)results)
typedef struct { int a; } S2;
typedef struct { int a, b; } S4;
typedef struct { int a, b, c; } S6;
typedef struct { char c[7]; } S7;
typedef struct { unsigned a : 3, b : 5; int c : 4; unsigned long d : 20; } B;
double gd = 2.5; float gf = 1.25f; long double gl = 3.75L;
S6 gs = {1, 2, 3}; S4 g4 = {7, 8}; S7 g7 = {"abcdef"};
long _huge big[15000];

S2 s2(int x) { S2 s; s.a = x * 3; return s; }
S4 s4(int x) { S4 s; s.a = x; s.b = -x; return s; }
S6 s6(int x) { S6 s; s.a = x; s.b = x + 1; s.c = x + 2; return s; }
S6 _pascal p6(int x, int y) { S6 s = gs; s.a += x; s.b -= y; return s; }
S4 _pascal p4(int x) { S4 s; s.a = x; s.b = x << 1; return s; }
S7 s7(int x) { S7 s = g7; s.c[x] = 'z'; return s; }
int takes(S6 a, int m, S2 b, S7 c) { return a.a * m + a.b + a.c + b.a + c.c[1]; }
double half(double x) { return x / 2; }
float third(float x) { return x / 3; }
double _pascal scaled(double x, int by) { return x * by; }
long double longer(long double x) { return x + gl; }
double sum(int n, float _far *p) { double s = 0; while (n--) s += *p++; return s; }
int order(double a, double b) { return (a < b) | (a <= b) << 1 | (a > b) << 2 | (a >= b) << 3 | (a == b) << 4 | (a != b) << 5; }
int truth(double x) { return (x ? 1 : 0) + (!x ? 2 : 0) + (x && gd ? 4 : 0) + (x || gd ? 8 : 0); }
int by_long(long v) {
    switch (v) {
    case -70000L: return 1;
    case 0: return 2;
    case 5: case 6: return 3;
    case 65536L: return 4;
    case 65541L: return 5;
    case 1000000L: return 6;
    case 2000000L: return 7;
    default: return 8;
    case 0x7FFFFFFFL: return 9;
    }
}
int by_unsigned(unsigned long v) { int n = 0; switch (v) { case 0xFFFFFFFFUL: n = 1; break; case 1: n = 2; case 2: n += 3; } return n; }
long huge_walk(void) {
    long _huge *p = big, _huge *q; long i, s = 0;
    for (i = 0; i < 15000; i++) p[i] = i;
    for (q = p + 14000; q < p + 14900; q += 7) s += *q;
    q--;
    s = s * 3 + (q - p);
    q -= 14380;
    s = s * 3 + *q++; s += *q;
    return s + (q > p) + (big + 14999 == p + 14999);
}
int bits(int x) {
    B b; int n; B _far *p = &b;
    b.a = b.b = 0; b.c = -3; b.d = 0x12345L;
    n = (b.a = x); n = n * 10 + (p->b += 7); n = n * 10 + b.a++; n = n * 10 + --p->a; n += (b.c -= 2); n += b.c++;
    b.d <<= 3; b.b *= 3;
    return n + (int)(b.d >> 4) + b.b + b.c;
}
/* (by a pointer: written to b itself, Microsoft C 8 leaves b.a = 5 ^ x out with /Oxs) */
B first_bits(int x) { B b = {5, 9, -2}; B _far *p = &b; b.d = 77777L; p->a = 5 ^ x; return b; }
void part(int n) {
    S6 a, b; S4 c; S2 d; S7 e; float fa[4]; int i; double x = n * 0.5; B k;
    if (n == 0) {
        d = s2(5); result[0] = d.a + s2(6).a;
        c = s4(9); result[1] = c.a * 100L + c.b + s4(4).b;
        a = b = s6(3); result[2] = a.a + b.b * 10 + a.c * 100 + s6(10).c * 1000L;
        a = p6(4, 5); result[3] = a.a + a.b * 100 + a.c * 10000L;
        c = p4(77); result[4] = c.a * 1000L + c.b;
        e = s7(2); result[5] = e.c[1] * 256L + e.c[2];
        result[6] = takes(s6(2), 5, s2(1), s7(1));
        a = n ? s6(1) : gs; result[7] = a.a + a.b + a.c; a = (n++, s6(8)); result[8] = a.a + n;
        result[9] = (n > 5 ? gs : a).b;
        n = 0;
        result[10] = huge_walk();
        for (i = 0; i < 5; i++) result[11 + i] = bits(i);
        k = first_bits(2); result[16] = k.a + k.b * 10 + k.c * 100 + (long)k.d * 1000;
        result[17] = by_long(-70000L) + 10L * by_long(0) + 100L * by_long(6) + 1000L * by_long(65536L) + 10000L * by_long(65541L) + 100000L * by_long(5);
        result[18] = by_long(1000000L) + 10L * by_long(2000000L) + 100L * by_long(0x7FFFFFFFL) + 1000L * by_long(1) + 10000L * by_long(65537L);
        result[19] = by_unsigned(0xFFFFFFFFUL) + 10 * by_unsigned(1) + 100 * by_unsigned(2) + 1000 * by_unsigned(0xFFFFL);
        return;
    }
    if (n >= 60) return;
    if (n < 20) return;
    for (i = 0; i < 4; i++) fa[i] = (float)(i * 1.5 + n);
    switch (n % 20) {
    case 0: result[n] = (long)(half(x) * 1000); break;
    case 1: result[n] = (long)(third((float)n) * 1000); break;
    case 2: result[n] = (long)scaled(x, -3); break;
    case 3: result[n] = (long)(longer(n) * 100); break;
    case 4: result[n] = (long)sum(4, fa); break;
    case 5: result[n] = order(x, 12.5) + 100L * order(12.5, x) + 10000L * order(x, 7.0); break;
    case 6: result[n] = truth(x) * 100 + truth(x - x); break;
    case 7: gf += n; gf -= 0.5; gf *= 2; result[n] = (long)gf; gf = 1.25f; break;
    case 8: i = n; i *= 1.5; i += gd; result[n] = i; break;
    case 9: x++; --x; x -= 1; result[n] = (long)(-x * 10); result[n] += (int)(x++); result[n] += (int)++x; break;
    case 10: result[n] = (unsigned)(x * 1000) + (unsigned long)(x * 100000.0); break;
    case 11: result[n] = (long)((n > 30 ? x : gd) * 8) + (char)x; break;
    case 12: gl = gl * 2 - 1; result[n] = (long)gl; gl = 3.75L; break;
    case 13: result[n] = (long)(((double)n - 40.0) * ((float)n + 1) / ((long double)n)); break;
    case 14: { unsigned long u = 3000000000UL + n; x = u; result[n] = (long)(x / 1000); break; }
    case 15: fa[n & 3] = fa[1] = 7; result[n] = (long)(fa[n & 3] + fa[1]); break;
    default: result[n] = (long)(x * x + gf / gd); break;
    }
}
void _far start(void) { int i; part(0); for (i = 20; i < 60; i++) part(i); }
