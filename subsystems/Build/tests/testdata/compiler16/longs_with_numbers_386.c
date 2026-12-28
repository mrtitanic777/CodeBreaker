/* switches: /AM /G3s /Oxs; /AM /G3s /Ox; /AL /G3s /Oxs; /AS /G3sw /Ox */
extern int _far _pascal f1(long, int); extern int _far _cdecl f2(int, long); extern int _far _cdecl f4(long, long); extern int f0(void); extern long _far _pascal f3(long); extern long g, h, k; extern unsigned long u, w, z; extern long _near arr[8]; extern long _near ar2[4][5]; extern long _far *fp; extern long *np; extern int i, j; extern unsigned m; extern char c; extern unsigned char uc; extern char _far *gp;
struct r { int k; long l; long n; char _far *p; struct r *q; struct r _far *fq; }; extern struct r _near rr; extern struct r _near *rp; extern struct r _far *rf;
void a1(void) { g &= 0xFF00; }
void a2(void) { g &= 0xFFFF; }
void a3(void) { g &= 0xFFFFFF; }
void a4(void) { g &= 0x7FFFFFFFL; }
void a5(void) { g &= 0xFF00FF00L; }
void a6(void) { g &= 0x12345678L; }
void a7(void) { g |= 0x1234; }
void a8(void) { g |= 0x12345678L; }
void a9(void) { g |= 0x80000000L; }
void b1(void) { g ^= 0xFFFFFFFFL; }
void b2(void) { g ^= 0x12345678L; }
void b3(void) { g &= ~0x10001L; }
void b4(void) { g = h & 0x7FFFFFFFL; }
void b5(void) { g = h & 0xFF00FF00L; }
void b6(void) { g = h & 0x12345678L; }
void b7(void) { g = h | 0x1234; }
void b8(void) { g = h | 1; }
void b9(void) { g = h | 0x80000000L; }
void c1(void) { g = h | 0x12345678L; }
void c2(void) { g = h ^ 1; }
void c3(void) { g = h ^ 0x10001L; }
void c4(void) { g = h & ~1L; }
void c5(void) { g = h & 0xFFFFFF; }
void c6(void) { g = (h + 1) & ~1L; }
void c7(void) { g = (h + 3) & ~3L; }
void c8(void) { g = (h + k) & 0xFFFF; }
void c9(void) { g = h + 0x10000L; }
void d1(void) { g = h - 0x10000L; }
void d2(void) { g = h + 70000L; }
void d3(void) { g = h - 1; }
void d4(void) { g = h + 1; }
void d5(void) { g += 0x10000L; }
void d6(void) { g += 127; }
void d7(void) { g += 128; }
void d8(void) { g += 0x8000L; }
void d9(void) { g -= 128; }
void e1(void) { g = h + 128; }
void e2(void) { g = -h - k; }
void e3(void) { g = h - (k - 5); }
void e4(void) { g = ~h & k; }
void e5(void) { g = -(h + k); }
void e6(void) { g = h + (k & u); }
void e7(void) { g = (h & k) + (u & w); }
void e8(void) { g = (h & k) - (u & w); }
void e9(void) { g = (h + k) - (u & w); }
void h1(long x) { long y = x; x = g; g = y; }
void h2(void) { long t = g; g = h; h = t; }
void h3(void) { long t = g; g = h; f0(); h = t; }
int h4(void) { long a = f3(1L), b = f3(2L); return f4(a, b); }
int h5(void) { long a = f3(1L); if (a == 5) return 1; g = a; return 2; }
int h6(void) { long a = f3(1L); g = a + 1; h = a; return f1(a, 1); }
int h7(long x) { x++; x = x + g; return f1(x, 1); }
int h8(long x) { x += g; if (x > 5) return f1(x, 1); return 0; }
int h9(long x) { if (x > g) g = x; return f1(x, 1); }
long k1(void) { if (g) return g; return h; }
long k2(long x) { if (x > 5) x = g; return x; }
long k3(long x) { while (x > 5) { f0(); x = x - g; } return x; }
void k4(int n) { while (n--) g += h; }
void k5(int n) { while (n--) { g += h; f0(); arr[n] = g; } }
void k6(struct r *q) { while (q->l) { q->l--; f0(); } }
void k7(struct r *q) { f0(); q->l = g; f0(); q->n = q->l; }
void k8(struct r _far *q) { f0(); q->l = g; f0(); q->n = q->l; }
long k9(void) { long s = 0; int n; for (n = 0; n < 8; n++) s += arr[n]; return s; }
void l1(void) { if (g > h) { g = h; } else { h = g + 1; } }
void l2(void) { g++; h--; if (g) k += 2; }
void l3(void) { g = i ? h : 0; }
void l4(void) { g = h > 0; }
void l5(void) { g = g < 0 ? -g : g; }
int l6(void) { return (int)g + (int)h; }
int l7(void) { return (int)(g + h); }
int l8(void) { return (int)((g + h) >> 16); }
void l9(void) { i = (int)(g - h); }
void m1(void) { i = (int)(g * h); }
void m2(void) { m = (unsigned)(u / 10); }
void m3(void) { i = (int)(g >> 3); }
long m4(long x) { return x + g * 3; }
long m5(long x) { g = x * 3; return x; }
void m6(void) { arr[0] = arr[1] = arr[2] = g; }
void m7(void) { g = (long)i + j; }
void m8(void) { g = (long)i - j; }
void m9(void) { g = (long)i << 16; }
void n1(void) { g = ((long)i << 16) | m; }
void n2(void) { g = (long)i << 3; }
void n3(void) { g = i; h = i; }
void n4(void) { g = i + 1; }
void n5(int n) { f0(); g = n; f0(); h = n; f0(); k = h + n; }
