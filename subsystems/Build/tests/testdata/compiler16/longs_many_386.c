/* switches: /AM /G3s /Oxs; /AM /G3s /Ox; /AL /G3s /Oxs; /AS /G3sw /Ox */
extern int _far _pascal f1(long, int); extern int _far _cdecl f2(int, long); extern int _far _cdecl f4(long, long); extern int f0(void); extern long _far _pascal f3(long); extern long g, h, k; extern unsigned long u, w, z; extern long _near arr[8]; extern long _far *fp; extern long *np, *mp; extern int i, j; extern unsigned m; extern char _far *gp; extern volatile long vl;
struct r { long l; long n; int i; unsigned w; }; extern struct r _near rs[8]; extern struct r _far *rp; extern unsigned char c;
void a1(int n) { arr[n] = g << 3; }
void a2(int n) { arr[n] = g + h + k; }
void a3(int n) { arr[n + 1] = arr[n] + 1; }
void a4(int n) { rs[n].l = rs[n].n + g; }
void a5(int n) { rs[n].n += rs[n].l; }
void a6(struct r _far *p, int n) { p[n].l = g + 1; }
void a7(struct r *p) { p->l = p->n; p->i = 5; p->n = g; }
int a8(void) { return f1((long)i, 1); }
int a9(void) { return f1((long)i + g, 1); }
int b1(void) { return f1((long)m, 1); }
void b2(void) { i = (int)(g >> 9); }
void b3(void) { i = (int)(g << 3); }
void b4(void) { i = (int)(g >> j); }
void b5(void) { i = (int)(g * h); }
void b6(void) { i = (int)(g % 10); }
int b7(void) { return (int)(g / 60); }
int b8(void) { return (int)(u % 60); }
void b9(void) { g = g * i / 100; }
void c1(void) { g = (g * i + 50) / 100; }
void c2(void) { g = h / 10 + k; }
void c3(void) { g = h / 10 * k; }
void c4(void) { g = (h + 1) / (k + 1); }
void c5(void) { g = (h + 1) * (k + 1); }
void c6(void) { u = w / 10 % 6; }
void c7(void) { g = 5 - h; }
void c8(void) { g = 0x10000L - h; }
void c9(void) { g = h - 0x10000L; }
void d1(void) { i = 5; j = 6; }
void d2(struct r *p) { p->i = 5; p->w = 6; }
void d3(struct r *p) { p->i += 5; p->w += 6; }
void d4(struct r *p) { p->i |= 0x100; p->w |= 0x200; }
int d5(struct r *p) { return p->i == 5 && p->w == 6; }
int d6(struct r *p) { return p->i == 5 && p->w == 0; }
int d7(struct r *p) { return p->i == 0 && p->w == 6; }
int d8(struct r *p) { return p->i == 0 && p->w == 0; }
int d9(struct r *p) { return p->i || p->w; }
void e1(struct r *p, struct r *q) { p->i = q->i; p->w = q->w; }
int e2(struct r *p) { return f2(p->w, g); }
int e3(void) { if (g == 0x10000L) return f0(); return 1; }
int e4(void) { if (g != 0) return f0(); return 1; }
int e5(void) { if (g > 0) return f0(); return 1; }
int e6(void) { if (u > 0) return f0(); return 1; }
int e7(void) { if (u >= 5) return f0(); return 1; }
int e8(void) { if (u < w) return f0(); return 1; }
int e9(void) { if (g - h > 0) return f0(); return 1; }
int h1(void) { if ((g & h) == 0) return f0(); return 1; }
int h2(void) { if ((u & 0x10001L) != 0) return f0(); return 1; }
int h3(void) { if (g * 3 > 100) return f0(); return 1; }
int h4(void) { while (g > h) g -= k; return 1; }
int h5(void) { do { g++; f0(); } while (g < 100); return 1; }
int h6(void) { return g > h; }
int h7(void) { return g == h; }
void h8(void) { g = g ? h : k; }
void h9(void) { g &= ~h; }
void k1(void) { g |= 1; }
void k2(void) { g |= 0x80000000L; }
void k3(void) { g &= 0x7FFFFFFFL; }
void k4(void) { g &= 0xFFFF0000L; }
void k5(void) { g ^= 0xFFFFFFFFL; }
void k6(void) { g = h & 0xFFFF; }
void k7(void) { g = (h >> 8) & 0xFF; }
void k8(void) { g = (g << 8) | c; }
void k9(void) { g = ((long)m << 16) | i; }
void l1(void) { g = h; i = 3; k = h; }
void l2(void) { g = h; f0(); k = h; }
void l3(void) { long x = g + h; f0(); k = x; }
void l4(void) { long x = g + h; k = x; g = x * 2; }
void l5(void) { *np++ = g; }
void l6(void) { g = *np++; }
void l7(void) { *fp++ = g; }
void l8(void) { g = *fp++; }
void l9(void) { g = rp->l; h = rp->n; }
void m1(void) { rp->l = g; rp->n = h; }
void m2(void) { rp->l = rp->n; rp->i = 0; rp->w = 0; }
void m3(void) { rp->l = 0; rp->n = 0; }
void m4(void) { rp->n = rp->l + rp->i; }
void m5(void) { g <<= 16; }
void m6(void) { g >>= 16; }
void m7(void) { u >>= 20; }
void m8(void) { u <<= 20; }
void m9(void) { g -= 1; h += 0x10000L; }
int n1(void) { return f4(g, 0); }
int n2(void) { return f4(0, g + h); }
int n3(void) { return f2((int)g, g); }
int n4(void) { return f4(g, g); }
int n5(void) { return f4(g + 1, h * 2); }
int n6(void) { return f4(g * h, h / k); }
void n7(void) { long x[3]; x[0] = g; x[1] = g + h; x[2] = 0; f4(x[0], x[1]); f2(1, (long)(void _far *)x); }
