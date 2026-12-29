/* switches: /AM /G2s /Oxs; /AM /G2sw /Ox; /AL /G2s /Oxs */
extern int g, k, t[20], w[20], z[4][5]; extern char c[20], e[20]; extern long l[20]; extern int _far u[20]; extern unsigned char b[21];
struct r { int a, b; char c, d; }; extern struct r y[10];
void a1(void) { int i; for (i = 0; i < 1; i++) t[i] = 0; }
void a2(void) { int i; for (i = 0; i < 2; i++) t[i] = 0; }
void a3(void) { int i; for (i = 0; i < 3; i++) t[i] = 0; }
void a4(void) { int i; for (i = 0; i < 4; i++) t[i] = 5; }
void a5(void) { int i; for (i = 0; i < 1; i++) c[i] = 0; }
void a6(void) { int i; for (i = 0; i < 3; i++) c[i] = 1; }
void a7(void) { int i; for (i = 0; i < 21; i++) b[i] = 255; }
void a8(int v) { int i; for (i = 0; i < 20; i++) t[i] = v; }
void a9(char v) { int i; for (i = 0; i < 20; i++) c[i] = v; }
void b1(int v) { int i; for (i = 0; i < 21; i++) c[i] = v; }
void b2(void) { int i; for (i = 0; i < 2; i++) t[i] = w[i]; }
void b3(void) { int i; for (i = 0; i < 4; i++) t[i] = w[i]; }
void b4(void) { int i; for (i = 0; i < 19; i++) c[i] = e[i]; }
void b5(void) { int i; for (i = 0; i < 20; i++) t[i] = w[i + 1]; }
void b6(void) { int i; for (i = 2; i < 20; i++) t[i] = w[i]; }
void b7(int n) { int i; for (i = 0; i < n; i++) t[i] = w[i]; }
void b8(int *p) { int i; for (i = 0; i < 20; i++) t[i] = p[i]; }
void b9(int *p) { int i; for (i = 0; i < 20; i++) p[i] = t[i]; }
void c1(int *p, int n) { int i; for (i = 1; i < n; i++) p[i] = 0; }
void c2(int *p, int n) { int i; for (i = 0; i < n - 1; i++) p[i] = 0; }
void c3(int *p, int n) { int i; for (i = 0; i <= n; i++) p[i] = 0; }
void c4(int *p, int n, int j) { int i; for (i = 0; i < n; i++) p[i + j] = 0; }
void c5(int *p, unsigned n) { unsigned i; for (i = 0; i < n; i++) p[i] = 0; }
int c6(int *p, int n) { int i; for (i = 0; i < n; i++) p[i] = 0; return i; }
int c7(int *p, int n) { int i; for (i = 0; i < n; i++) p[i] = 0; return n; }
int *c8(int *p, int n) { int i; for (i = 0; i < n; i++) p[i] = 0; return p; }
void c9(int *p, int n) { int i; for (i = 0; i < n; i++) p[i] = 7; g = n; }
void d1(int n) { int i; for (i = 0; i < n; i++) t[i] = 0; }
void d2(int n) { int i; for (i = 0; i < n; i++) c[i] = 0; }
void d3(int _far *p, int n) { int i; for (i = 0; i < n; i++) p[i] = 5; }
void d4(int _far *p) { int i; for (i = 0; i < 20; i++) p[i] = 0; }
void d5(char _far *p) { int i; for (i = 0; i < 20; i++) p[i] = 0; }
void d6(int *p, int *q, int n) { int i; for (i = 0; i < n; i++) { p[i] = 0; q[i] = 0; } }
void d7(void) { int i; for (i = 0; i < 20; i++) { t[i] = 0; w[i] = 1; } }
void d8(void) { int i; g = 1; for (i = 0; i < 20; i++) t[i] = 0; k = 2; }
void d9(void) { int i; for (i = 0; i < 20; i++) t[i] = 0; for (i = 0; i < 20; i++) w[i] = 0; }
void e1(int i) { int j; for (j = 0; j < 5; j++) z[i][j] = 0; }
void e2(void) { int i, j; for (i = 0; i < 4; i++) for (j = 0; j < 5; j++) z[i][j] = 0; }
void e3(void) { int a[10], i; for (i = 0; i < 10; i++) a[i] = 0; k = a[g]; }
void e4(void) { char a[10]; int i; for (i = 0; i < 10; i++) a[i] = 0; k = a[g]; }
int e5(void) { int a[10], i, s = 0; for (i = 0; i < 10; i++) a[i] = t[i]; for (i = 0; i < 10; i++) s += a[i]; return s; }
void e6(int *p, int n) { while (n-- > 0) *p++ = 0; }
void e7(char *p, int n) { while (n > 0) { *p++ = 0; n--; } }
void e8(char *p, int n) { while (n > 0) { *p = 0; p++; n--; } }
void e9(char _far *p, unsigned n) { while (n) { *p++ = 0; n--; } }
void f1(long *p) { int i; for (i = 0; i < 5; i++) p[i] = 0; }
void f2(int **p, int n) { int i; for (i = 0; i < n; i++) p[i] = 0; }
void f3(void) { int i; for (i = 0; i < 10; i++) y[i].a = 0; }
void f4(void) { int i; for (i = 0; i < 20; i++) t[i] = g + 1; }
void f5(int v) { int i; for (i = 0; i < 20; i++) t[i] = v + 1; }
void f6(int *p, int n) { if (g) { int i; for (i = 0; i < n; i++) p[i] = 0; } }
void f7(int *p, int n) { register int i = 0; do { p[i] = 0; i++; } while (i < n); }
void f8(unsigned char *p, int n) { int i; for (i = 0; i < n; i++) p[i] = 0xff; }
