/* switches: /AM /G3s /Oxs; /AM /G3s /Ox; /AL /G3s /Oxs; /AS /G3sw /Ox */
extern int _far _pascal f1(long, int); extern int _far _cdecl f2(int, long); extern int _far _cdecl f4(long, long); extern int f0(void); extern long _far _pascal f3(long); extern long g, h, k; extern unsigned long u, w, z; extern long _near arr[8]; extern long _far *fp; extern long *np, *mp; extern int i, j; extern unsigned m; extern char _far *gp; extern volatile long vl;
struct r { long l; long n; }; struct s { int a[7]; }; struct t { char c[5]; }; struct v { int a[30]; }; struct x { int a[5]; }; extern struct r r1, r2; extern struct s s1, s2; extern struct t t1, t2; extern struct v v1, v2; extern struct x x1, x2; extern int f7(struct s, struct r); extern int f8(struct v);
void a1(void) { g = vl; }
void a2(void) { vl = g; }
void a3(void) { vl = 0; }
void a4(void) { vl += 5; }
int a5(void) { if (vl == 5) return f0(); return 1; }
int a6(void) { return f1(vl, 1); }
void a7(void) { r1 = r2; }
void a8(void) { s1 = s2; }
void a9(void) { t1 = t2; }
void b1(void) { v1 = v2; }
void b2(void) { x1 = x2; }
void b3(struct r _far *p) { r1 = *p; }
void b4(struct r _far *p) { *p = r1; }
int b5(void) { return f7(s1, r1); }
int b6(void) { return f8(v1); }
long b7(long x, long y, long a) { return x + y + a; }
long b8(long x, long y, long a) { return x & y & a; }
long b9(long x, long y) { return (x + y) & 0xFFFF00FFL; }
long c1(long x) { return x << 1; }
long c5(long x) { return x >> 9; }
long c6(long x) { return x << 13; }
long c7(long x, int n) { return x << n; }
long c8(long x, long y) { return x * y; }
long c9(long x, long y) { return x / y; }
long d1(long x) { return x * 10; }
long d2(long x) { return x * 7; }
long d3(long x, long y) { return (x + y) << 1; }
long d5(long x, long y) { return (x << 3) + y; }
void d6(void) { g = h << 9; }
void d7(void) { g = h >> 9; }
void d8(void) { g = h << 13; }
void d9(void) { u = w >> 13; }
void e1(void) { g = h << i; }
void e2(void) { g = h >> i; }
void e3(void) { u >>= i; }
void e4(void) { g = h * 5; }
void e5(void) { g = h * 100; }
void e6(void) { g = *np * *mp; }
void e7(int *p) { g = *(long *)p * *(long *)(p + 7); }
void e8(void) { g = arr[i] * arr[j]; }
void e9(void) { *np += *mp * 3; }
void h1(void) { g = 1000 / h; }
void h2(void) { g = 100000L - h; }
int h3(void) { return f4(5, 70000L); }
int h4(void) { return f4(70000L, 0x7FFF7FFFL); }
int h5(void) { return f4(-1, 200); }
int h6(void) { return f2(1, 2) + f2(300, 0x01230456L); }
void h7(void) { i = (int)g; h = g; }
void h8(void) { h = g; i = (int)g; }
void h9(void) { h = g; i = (int)(g >> 16); k = g + 1; }
long k1(void) { g = h & k; return g; }
long k2(void) { g = h & k; k = g; return g; }
long k3(void) { g = h + 1; k = g + 1; return g; }
long k4(void) { g = h + 1; i = 5; return g; }
long k5(void) { g = h & 0x12345678L; return g; }
long k6(void) { return (h & k) + 5; }
int k7(void) { if (g + h > 5) return f0(); return 1; }
int k8(void) { if ((g ^ h) == 70000L) return f0(); return 1; }
long k9(void) { long x = g; if (x == 5) return h; return x; }
long l1(void) { long x = g + h; if (x == 5) return h; return x; }
long l2(void) { long x = g + h; if (x > k) return h; return x; }
long l3(void) { long x = g; if (x) return x; return h; }
long l4(void) { long x = g + h; if (x) return x; return h; }
long l5(int n) { return n ? g + h + k : 0; }
void l6(int n) { if (n) g = 0; else g = h; k = 5; }
void l7(void) { i = 0; g = 0; j = 0; }
void l8(void) { i = 7; g = 7; j = 7; }
void l9(void) { g = 0x50005L; }
void m1(void) { g = 0x50005L; i = 5; }
void m2(void) { u = 0xFFFFFFFFL; i = -1; }
void m3(void) { fp = 0; gp = 0; }
void m4(void) { np = 0; fp = 0; }
int m5(void) { return g < 0 || h >= 0; }
int m6(void) { return g > 0 && h <= 0; }
int m7(void) { return (g > h) + (h < 5); }
void m8(void) { g = (g + h) / 2; }
void m9(void) { g = (h * k) >> 16; }
void n1(void) { g = (h * k) >> 3; }
void n2(void) { g = (long)i * j / 100; }
void n3(void) { i = (int)((long)i * j / 100); }
void n4(void) { i = (int)(g * i / 100); }
void n5(void) { i = (int)(g * i + 50) / 100; }
void n6(void) { g = f3(h) * 10 + k; }
