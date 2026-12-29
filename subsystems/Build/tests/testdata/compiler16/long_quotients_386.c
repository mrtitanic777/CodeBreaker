/* switches: /AM /G3s /Ox ; /AM /G3s /Oxs ; /AS /G3s /Ox */
long g, h, k; unsigned long u; int i, j; unsigned w; struct r { long a; int b; } s; long arr[5];
extern void f1(int); extern void f2(long); extern long fl(void);
void a1(void) { i = (int)(g / 10); }
void a2(void) { h = g / 10; }
int a3(void) { return (int)(g / 10); }
long a4(void) { return g / 10; }
void a5(void) { i = (int)(g % 10); }
int a6(void) { return (int)(g % 10); }
void a7(void) { i = (int)(u / 10); }
int a8(void) { return (int)(u / 10); }
void a9(void) { i = (int)(u % 10); }
int b1(void) { return (int)(u % 10); }
void b2(void) { f1((int)(g / 10)); }
void b3(void) { f2(g / 10); }
int b4(void) { return (int)(g / 10) == i; }
void b5(void) { if ((int)(g / 10) == i) j = 1; }
void b6(void) { if (g / 10 == h) j = 1; }
void b7(void) { h = g / 10 + 1; }
void b8(void) { i = (int)(g / 10) + 1; }
int b9(void) { return (int)(g / 10) + 1; }
int c1(long x) { return (int)(x / 10); }
void c2(long x) { i = (int)(x / 10); }
void c3(long *p) { i = (int)(*p / 10); }
void c4(void) { i = (int)(g / h); }
int c5(void) { return (int)(g / h); }
void c6(void) { i = (int)(g * h / 10); }
void c7(void) { i = (int)(fl() / 10); }
void c8(void) { g /= 10; }
void c9(void) { g = g % 10; }
void d1(void) { i = (int)(g / 10); j = 5; }
void d2(void) { i = (int)(g / 10); j = i; }
int d3(void) { i = (int)(g / 10); return 0; }
int d4(void) { return i = (int)(g / 10); }
void d5(void) { i = (int)(g / 100000); }
void d6(void) { s.b = (int)(s.a / 10); }
void d7(void) { i = (int)((g + 1) / 10); }
void d8(void) { i = (int)(g * 100); }
void d9(void) { h = g * 100; }
long e1(void) { return g * 100; }
void e2(void) { h = g / 10; k = h; }
void e3(void) { i = (int)(g / 10) + (int)(h / 10); }
void e4(int n) { i = (int)(g / n); }
long e5(void) { return g / i; }
void e6(void) { w = (unsigned)(u / 10); }
void e7(void) { h = g / 10; i = (int)(g % 10); }
void e8(long _far *p) { *p /= 10; }
void e9(long _far *p) { i = (int)(*p / 10); }
