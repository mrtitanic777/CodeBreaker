/* switches: /AM /G3s /Oxs; /AM /G3s /Ox; /AL /G3s /Oxs; /AS /G3sw /Ox */
extern int _far _pascal f1(long, int); extern int _far _cdecl f2(int, long); extern int f0(void); extern long _far _pascal f3(long); extern long g, h, k; extern unsigned long u, w; extern long _near arr[8]; extern long _far *fp; extern long *np; extern int i; extern unsigned m;
struct r { int k; long l; long n; char _far *p; }; extern struct r _near rr;
/* copies */
void a1(long _far *q) { *q = g; }
void a2(long _far *q) { g = *q; }
void a3(long _far *q, long _far *p) { *q = *p; }
void a4(long *q) { *q = g; }
void a5(long *q) { g = *q; }
void a6(long *q, long *p) { *q = *p; }
void a7(int n) { arr[n] = g; }
void a8(int n) { g = arr[n]; }
void a9(int n, int j) { arr[n] = arr[j]; }
void b1(long _far *q, int n) { q[n] = g; }
void b2(long _far *q, int n) { g = q[n]; }
void b3(void) { rr.l = rr.n; }
void b4(struct r *q) { q->l = q->n; }
void b5(struct r _far *q) { q->l = q->n; }
void b6(void) { *fp = g; }
void b7(void) { g = *fp; }
void b8(void) { *np = g; }
void b9(void) { g = *np; }
void c1(long x) { long y = x; g = y; h = y; f0(); k = y; }
void c2(long _far *q, long x) { *q = x; }
void c3(long _far *q, long x) { q[2] = x; q[3] = x; }
void c4(long _far *q) { q[2] = 0; }
void c5(long _far *q) { q[2] = 5; }
void c6(long _far *q) { q[2] = 0x12345678L; }
void c7(long *q) { q[2] = 0; }
void c8(long *q) { *q = 1; q[1] = 0; q[2] = 0; }
void c9(void) { g = 0; h = 0; k = 0; }
void d1(void) { g = 1; h = 1; k = 1; }
void d2(void) { g = h = k; }
void d3(void) { g = h = 0; }
void d4(void) { g = h = 7; }
long d5(void) { return g = h; }
void d6(void) { g = i; }
void d7(void) { u = m; }
void d8(void) { g = f0(); }
void d9(void) { g = f3(1L); }
void e1(void) { g = -1; }
void e2(int n) { long l[3]; l[n] = g; l[0] = h; f3(l[1]); f3(l[n]); f2(1, (long)(long _far *)l); }
void e3(void) { if (f0()) g = h; else g = k; }
void e4(char _far *p) { fp = (long _far *)p; }
void e5(void) { g = (long)fp; }
void e6(void) { fp = &g; }
void e7(void) { np = &g; }
void e8(long x) { rr.n = x; rr.p = (char _far *)x; }
void e9(void) { arr[2] = arr[1]; arr[3] = g; }
