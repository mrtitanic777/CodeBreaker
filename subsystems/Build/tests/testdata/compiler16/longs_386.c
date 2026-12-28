/* switches: /AM /G3s /Oxs; /AM /G3s /Ox */
extern int _far _pascal f1(long, int); extern long _far _pascal f3(long); extern long g, h; extern char _far *gp; extern unsigned long u;
struct r { int k; long l; char _far *p; };
int a1(void) { g = h; return 0; }
int a2(long x) { g = x; h = x; return 0; }
int a3(long x, long y) { return x == y; }
int a4(long x, long y) { return x < y; }
int a5(long x) { return x == 0; }
int a6(long x) { if (x > 100L) return 1; return 2; }
int a7(void) { g += h; return 0; }
int a8(void) { g += 5; return 0; }
int a9(void) { g++; return 0; }
int b1(void) { g = 0; return 0; }
int b2(void) { g = 70000L; return 0; }
long b3(long x, long y) { return x + y; }
long b4(long x, long y) { return x * y; }
long b5(long x, long y) { return x / y; }
unsigned long b6(unsigned long x, unsigned long y) { return x % y; }
long b7(long x) { return x << 4; }
long b8(long x, int n) { return x >> n; }
long b9(long x) { return x & 0xFFL; }
int c1(int i) { return f1((long)i, 1); }
int c2(unsigned i) { return f1((long)i, 1); }
int c3(long x) { long y = x + 1; f1(y, 1); return f1(y, 2); }
long c4(long x) { long y = f3(x); return y + f3(y); }
int c5(struct r _far *q) { q->l = g; q->p = gp; return 0; }
int c6(struct r _far *q) { return f1(q->l, q->k); }
int c7(struct r *q, struct r *w) { q->l = w->l; return 0; }
int c8(long x) { if (x) f1(x, 3); return 0; }
int c9(void) { return f1(g - h, 1); }
int d1(void) { return f1(g * 10, 1); }
int d2(void) { u >>= 3; return 0; }
int d3(void) { return f1(f3(1L), 1); }
int d4(char _far *p) { gp = p + 3; return 0; }
int d5(int a, int b) { return f1((long)a * b, 1); }
int d6(long x) { return (int)(x >> 16); }
int d7(long x) { return (int)x; }
int d8(void) { long l = g; h = l; return (int)l; }
int d9(long x) { while (x > 0) { x -= 3; f1(x, 0); } return 0; }
