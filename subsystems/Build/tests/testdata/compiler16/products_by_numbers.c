/* switches: /AM /G2s /Ox ; /AM /G2s /Oxs ; /AM /G3s /Ox */
struct six { int a, b, c; };
struct six s6[20];
long g, h; int a, b, c; unsigned u; unsigned char ch; unsigned long ug;
extern void f1(int);
int a1(void) { return (int)(g * 100); }
int a2(void) { return (int)(g * h); }
int a3(int x) { return (int)(g * x); }
int a4(void) { return (int)(g * 10 + h); }
int a5(int x) { return (x + 1) * 6; }
int a6(int x) { return (x + 1) * 100; }
int a7(int x) { return (x + 1) * 4; }
int a8(int x) { return (x - 3) * 3; }
long a9(void) { return (g + 1) * 3; }
long b1(void) { return (g + 1) * 100; }
long b2(int x) { return (x + 1) * 10L; }
void b3(void) { a *= 100; }
void b4(int x) { x *= 10; f1(x); f1(x); }
void b5(int *p) { *p *= 10; }
void b6(int *p) { *p *= 100; }
void b7(void) { a *= 7; b = a; }
int b8(void) { return a *= 5; }
void b9(int x) { a = x; x *= 3; if (a) f1(x); }
void c1(void) { u *= 100; }
void c2(void) { a *= b; }
void c3(void) { a = a * 100; }
void c4(void) { a = 6 * a; }
void c5(void) { a *= -3; }
void c6(int i) { s6[i].a *= 6; }
void c7(void) { ch *= 100; }
long c8(void) { return g * -1; }
long c9(void) { return g * -8; }
long d1(void) { return g * -100; }
void d2(void) { g *= -1; }
void d3(void) { g *= -3; }
int d4(int x) { return x * 6 + 6; }
int d5(int x, int y) { return y - x * 100; }
int d6(int x, int y) { return y - x / 3; }
long d7(int x) { return (long)x * 3; }
long d8(int x) { return (long)x * 100; }
long d9(unsigned x) { return (unsigned long)x * 7; }
long e1(unsigned char x) { return (long)x * 7; }
long e2(int x) { return (long)x * -7; }
int e3(int x) { return (x * 3) * 5; }
int e4(int x) { return x * 3 + x * 7; }
int e5(int x) { return x * 10 / 10; }
int e6(unsigned x) { return (int)(x * 9 >> 3); }
