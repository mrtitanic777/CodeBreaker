/* switches: /AM /G2s /Oxs ; /AM /G2s /Ox ; /AM /G3s /Oxs ; /AM /G0s /Ox */
int a, b; unsigned u; unsigned char ch; signed char sc; long g; int _far *fp; int *np;
int a1(void) { return a % 7; }
int a2(void) { return a % -7; }
int a3(void) { return a / -7; }
int a4(int y) { return y - a / 7; }
void a5(void) { a /= 7; }
void a6(void) { a %= 7; }
void a7(void) { a /= -7; }
void a8(void) { a %= -7; }
int a9(void) { return -(a / 7); }
unsigned b1(void) { return u % 7; }
void b2(void) { u /= 10; }
void b3(void) { b = a / 10; }
void b4(int *p) { *p /= 10; }
void b5(void) { *fp /= 10; }
int b6(void) { return *np % 10; }
void b7(void) { a = -a; }
void b8(void) { a = ~a; }
void b9(void) { g = -g; }
void c1(void) { g = ~g; }
void c2(void) { ch = -ch; }
void c3(void) { a *= 2; }
void c4(void) { a *= 16; }
void c5(void) { a = a << 3; }
void c6(void) { a = a * 4; }
void c7(int *p) { *p = -*p; }
void c8(int x) { x = -x; a = x; b = x; }
int c9(void) { return a = -a; }
int d1(void) { return a *= 4; }
void d2(void) { a = -b; }
void d3(int *p) { *p *= 8; }
void d4(void) { a *= -4; }
void d5(void) { ch *= 4; }
void d6(void) { sc = sc * 2; }
void d7(void) { a -= b * 5; }
void d8(void) { a += b * 5; }
void d9(void) { a = b - a; }
void e1(void) { a -= b / 5; }
int e2(int x) { return x * 9; }
long e3(long x) { return x * 9; }
