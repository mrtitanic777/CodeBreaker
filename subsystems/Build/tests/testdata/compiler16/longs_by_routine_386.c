/* switches: /AM /G3s /Oxs; /AM /G3s /Ox; /AL /G3s /Oxs; /AS /G3sw /Ox */
extern int _far _pascal f1(long, int); extern int _far _cdecl f2(int, long); extern int _far _cdecl f4(long, long); extern int f0(void); extern long _far _pascal f3(long); extern long g, h, k; extern unsigned long u, w, z; extern long _near arr[8]; extern long _near ar2[4][5]; extern long _far *fp; extern long *np; extern int i, j; extern unsigned m; extern char c; extern unsigned char uc; extern char _far *gp;
struct r { int k; long l; long n; char _far *p; struct r *q; struct r _far *fq; }; extern struct r _near rr; extern struct r _near *rp; extern struct r _far *rf;
void a1(void) { g = h * (k + 1); }
void a2(void) { g = (h + 1) * (k + 1); }
void a3(void) { g = (h + 1) * 10; }
void a4(void) { g = h * k * 3; }
void a5(void) { g = h * i; }
void a6(void) { g = (long)i * 10; }
void a7(void) { g = (long)i * j; }
void a8(long x) { g = x * g; }
void a9(long *q) { g = *q * h; }
void b1(long _far *q, long _far *p) { g = *q * *p; }
void b2(int n) { g = arr[n] * h; }
void b3(void) { g = h / (k + 1); }
void b4(void) { g = (h + 1) / k; }
void b5(void) { g = (h + 1) / 10; }
void b6(void) { u = w / 10; }
void b7(void) { u = w % 10; }
void b8(void) { g = h % 10; }
void b9(void) { g = h % k; }
void c1(void) { u = w % z; }
void c2(void) { g = h % 8; }
int c3(void) { return (int)(h * k); }
int c4(void) { return (int)(h / 10); }
int c5(void) { return (int)(h * 10) + 1; }
int c6(void) { return f1(h / 10, 1); }
int c7(void) { return f1(h * k, i); }
int c8(void) { return f1(f3(1L) * k, i); }
void c9(void) { g = f3(1L) * k; }
void d1(void) { g = f3(1L) / 3; }
void d2(void) { g = f3(1L) << 3; }
void d3(void) { g = f3(1L) + 3; }
int d4(void) { return h * k == g; }
int d5(void) { return h * k > 5; }
int d6(void) { return h * k != 0; }
long d7(void) { return h * k + 1; }
long d8(void) { return h * 10 + 1; }
int e1(void) { return (int)(h << 3); }
int e3(void) { return (int)(h >> 12); }
void e4(void) { g = (h + k) << 3; }
void e5(void) { g = (h << 3) + k; }
void e6(void) { g = k + (h << 3); }
void e7(void) { g = k - (h << 3); }
void e8(void) { g = (h * 10) + (k * 6); }
void e9(void) { g = (h * 10) / k; }
void h1(int n) { g = h << (n + 1); }
void h2(int n) { g = h >> n; }
void h3(int n) { u = w >> n; }
void h4(int n) { u = w >> 8; }
void h5(int n) { u = w << 8; }
void h6(int n) { u = w << 12; }
void h7(int n) { g = h >> 8; }
void h8(int n) { g = h << 2; }
void h9(void) { g = h * 2; }
void k1(void) { g = h * 3; }
void k2(void) { g = h * -1; }
void k3(void) { g = h * 70000L; }
void k4(void) { u = w * m; }
void k5(void) { u = (unsigned long)m * m; }
void k6(void) { u = (unsigned long)m * 10; }
void k7(void) { g = h / 2; }
void k8(void) { g = h / 1000; h = h % 1000; }
void k9(void) { *np *= h; }
void l1(void) { *np *= 10; }
void l2(void) { *np /= 10; }
void l3(void) { *np <<= 3; }
void l4(int n) { arr[n] *= 10; }
void l5(int n) { arr[n] <<= 3; }
void l6(int n) { arr[n] /= h; }
void l7(void) { *fp *= h; }
void l8(void) { *fp /= 10; }
void l9(void) { *fp >>= i; }
void m1(void) { g >>= i + 1; }
void m2(void) { g *= h + k; }
void m3(void) { g *= i; }
void m4(void) { g %= 10; }
void m5(struct r *q) { q->l *= 10; q->n *= q->l; }
long m6(void) { return g *= 10; }
int m7(void) { return f1(g <<= 3, 1); }
void m8(long x) { x *= 10; f3(x); f3(x); }
void m9(long x) { long y = x * 3; g = y; f3(y); }
void n1(void) { g = h * k; h = g; }
void n2(void) { fp[i] = h * k; }
void n3(void) { arr[i] = h * k; }
void n4(void) { *np = h * k; }
void n5(void) { arr[i] = h * 10; }
void n6(void) { arr[i] = h << 4; }
void n7(void) { *np = h << 4; }
void n8(void) { g = i * 10; }
void n9(void) { g = h * 100 / k; }
