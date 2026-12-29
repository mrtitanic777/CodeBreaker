/* switches: /AM /G3s /Ox ; /AM /G3s /Oxs ; /AL /G3s /Oxs */
long g, h, k; int i, j, ar[5]; long _far *q; struct r { long a; int b; } s; char c;
extern void f1(int); extern void f2(long);
void a1(void) { i = (int)(g / 10); h = g * k; }
void a2(void) { i = (int)(g / 10); h = k; }
void a3(void) { i = (int)(g / 10); h = g + k; }
void a4(void) { i = (int)(g / 10); f2(g); }
void a5(void) { i = (int)(g / 10); f2(g / 7); }
void a6(void) { i = (int)(g / 10); j = (int)(g / 7); h = g / 5; }
int a7(void) { i = (int)(g / 10); return (int)(g % 10); }
void a8(void) { ar[(int)(g / 10)] = (int)(h / 10); }
int a9(void) { return (int)(g / 10) * (int)(h / 10); }
int b1(void) { return (int)(g / 10) < 5; }
int b2(void) { return (int)(g / 10) == 0 || i; }
void b3(void) { if ((int)(g / 10) > 5 && (int)(h / 10) < 5) i = 1; }
void b4(void) { if ((int)(g / 10) == (int)(h / 10)) i = 1; }
void b5(void) { i = (int)(g / 10) == 5; }
void b6(int x) { x = (int)(g / 10); f1(x); }
void b7(void) { int x = (int)(g / 10); int *p = &x; f1(*p); *p = 5; }
void c1(long _far *p) { *p /= 10; }
void c2(long _far *p) { *p %= 10; }
void c3(long _far *p, long a) { *p *= a; }
void c4(long _far *p) { *p <<= 3; }
void c5(long _far *p, int n) { *p <<= n; }
void c6(long _far *p) { *p += 5; }
void c7(long _far *p, long a) { *p = *p + a; }
void c8(long _far *p) { *p = *p / 10; }
void c9(long _far *p) { p[1] /= 10; }
void d1(long _far *p, int n) { p[n] /= 10; }
void d2(void) { *q /= 10; }
void d3(struct r _far *p) { p->a /= 10; }
void d4(long _far *p, long a) { *p /= a; }
void d5(long _far *p) { *p = -*p; }
void d6(long _far *p) { *p >>= 5; }
void d7(unsigned long _far *p) { *p >>= 1; }
void d8(long _far *p, long _far *o) { *p = *o / 10; }
long d9(long _far *p) { *p /= 10; return *p; }
void e1(long _far *p) { *p /= 10; p[1] = 5; }
void e2(long *p) { *p /= 10; }
void e3(long *p) { *p <<= 3; }
void e4(long _far *p) { *p <<= 1; }
void e5(long _far *p) { *p = *p * 100; }
void e6(int _far *p, int a) { *p *= a; }
void e7(int _far *p) { *p /= 10; f1(*p); }
void e8(long _far *p) { *p *= 10; }
