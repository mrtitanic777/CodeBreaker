/* switches: /AM /G3s /Oxs; /AM /G3s /Ox; /AL /G3s /Oxs; /AS /G3sw /Ox */
extern int _far _pascal f1(long, int); extern int _far _cdecl f2(int, long); extern int _far _cdecl f4(long, long); extern int f0(void); extern long _far _pascal f3(long); extern long g, h, k; extern unsigned long u, w, z; extern long _near arr[8]; extern long _near ar2[4][5]; extern long _far *fp; extern long *np; extern int i, j; extern unsigned m; extern char c; extern unsigned char uc; extern char _far *gp;
struct r { int k; long l; long n; char _far *p; struct r *q; struct r _far *fq; }; extern struct r _near rr; extern struct r _near *rp; extern struct r _far *rf;
void a1(struct r *q) { q->q->l = g; }
void a2(struct r _far *q) { q->fq->l = g; }
void a3(struct r _far *q) { q->fq->l = q->l; }
void a4(int n, int o) { arr[n + o] = g; }
void a5(int n) { arr[n + 1] = g; }
void a6(long *q, int n) { q[n] = g; }
void a7(long *q, int n) { q[n] = h + g; }
void a8(long *q, int n) { g = q[n]; }
void a9(struct r *q) { q->l = g + 1; }
void b1(int n) { arr[n] = g + 1; }
void b2(int n) { arr[n] = arr[n] + 1; }
void b3(int n) { arr[n] = -1; }
void b4(int n) { arr[n] = 0; }
void b5(void) { *np = 0; }
void b6(void) { g = 0; }
int b7(void) { g = 0; return 1; }
int b8(void) { g = 0; h = 5; return 0; }
void b9(void) { g = 0; i = 0; }
void c1(void) { i = 0; g = 0; }
void c2(void) { *fp = 0; f0(); }
void c3(void) { g = 0; f0(); h = 0; }
void c4(void) { g = 1; }
void c5(void) { g = 1; h = 2; k = 1; }
void c6(void) { *np = g; *np = h; }
void c7(struct r _far *q) { q->l = g; q->n = h; }
void c8(struct r _far *q, long x) { q->l = x; q->n = g; }
void c9(struct r *q, long x) { q->l = x; q->n = g; }
long d1(long x) { return g = x; }
long d2(long x) { g = x; h = x; return x; }
long d3(long x) { g = x + 1; return g; }
int d4(long x) { g = x + 1; return (int)g; }
int d5(long x) { g = x; return (int)(x >> 16); }
int d6(long x) { g = x; return f1(x, 1); }
int d7(long x) { g = x + 3; return f1(g, 1); }
int d8(long x) { g = x + 3; return f0() + f1(g, 1); }
int d9(long x, long y) { return f1(x - y, 1); }
int e1(long x) { return f4(x + 1, x - 1); }
int e2(long x) { return f4(g, g); }
int e3(void) { return f1(g + 1, 1) + f1(g + 1, 2); }
int e4(long *q) { return f1(*q, 1); }
int e5(long *q) { return f1(*q + 1, 1); }
int e6(int n) { return f1(arr[n] + 1, 1); }
int e7(int n) { return f1(arr[n] + arr[n + 1], 1); }
int e8(int n) { return f1((long)n + g, 1); }
int e9(int n) { g = n; return n; }
int h1(int n) { g = n; h = n; return f1((long)n, n); }
void h2(int n) { g = c; h = uc; }
void h3(unsigned n) { g = n; g += n; }
void h4(void) { g = c + h; }
void h5(void) { g = uc + h; }
void h6(void) { g = (long)gp; gp = gp + 3; }
void h7(void) { gp = gp + i; }
void h8(int n) { rf->p = gp; rr.p = gp + 2; }
void h9(int n) { rp->p = gp; rr.p = rf->p; }
void k1(char _far *p) { rf->p = p; rr.p = p; }
void k2(void) { rr.p = (char _far *)&g; }
void k3(void) { ar2[i][j] = g; }
void k4(void) { g = ar2[i][j]; }
void k5(void) { arr[i] = arr[j] + g; }
void k6(void) { static long s; s = g; h = s; }
