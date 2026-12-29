/* switches: /AM /G2s /Oxs; /AM /G2sw /Ox */
extern int g, k, m, t[20], w[20], z[4][5]; extern char c[20], e[20]; extern long l[20]; extern int _far u[20];
struct r { int a, b; char c, d; }; extern struct r y[10];
int a1(void) { int i, s = 0; for (i = 0; i < 20; i++) s += t[i] + w[i]; return s; }
void a2(void) { int i; for (i = 0; i < 20; i++) t[i] = w[i] + 1; }
void a3(void) { int i; for (i = 0; i < 20; i++) { t[i] = 0; w[i] = 0; } }
void a4(void) { int i; for (i = 0; i < 20; i++) { t[i] = i; w[i] = i; } }
void a5(void) { int i; for (i = 2; i < 20; i++) t[i] = 0; }
void a6(void) { int i; for (i = 2; i < 20; i++) t[i] = i; }
void a7(void) { int i; for (i = 0; i < 20; i += 2) t[i] = i; }
void a8(void) { int i; for (i = 19; i >= 0; i--) t[i] = i; }
void a9(void) { int i; for (i = 19; i >= 0; i--) t[i] = 0; }
void b1(void) { int i; for (i = 0; i < 20; i++) t[i] = t[i] + 1; }
void b2(void) { int i; for (i = 0; i < 19; i++) t[i] = t[i + 1]; }
void b3(void) { int i; for (i = 1; i < 20; i++) t[i] = t[i - 1]; }
void b4(void) { int i; for (i = 0; i < 20; i++) c[i] = e[i]; }
void b5(void) { int i; for (i = 0; i < 20; i++) l[i] = 0; }
void b6(void) { int i; for (i = 0; i < 20; i++) u[i] = 0; }
int b7(void) { int i, s = 0; for (i = 0; i < 20; i++) s += u[i]; return s; }
int b8(void) { int i, s = 0; for (i = 0; i < 10; i++) s += y[i].b; return s; }
int b9(void) { int i, s = 0; for (i = 0; i < 10; i++) s += y[i].d; return s; }
int d1(int v) { int i; for (i = 0; i < 20; i++) if (t[i] == v) return i; return -1; }
int d2(int v) { int i; for (i = 0; i < 20; i++) if (t[i] == v) break; return i; }
int d3(int v) { int i, n = 0; for (i = 0; i < 20; i++) if (t[i] == v) n++; return n; }
int d4(int *p) { int i = 0; while (p[i]) i++; return i; }
int d5(int *p) { int i = 0, s = 0; while (p[i]) { s += p[i]; i++; } return s; }
int d6(char *p) { int i = 0; while (p[i]) i++; return i; }
int d7(int *p, int n) { int i = 0, s = 0; while (i < n) { s += p[i]; i++; } return s; }
int d8(int *p, int n) { int i = 0, s = 0; do { s += p[i]; i++; } while (i < n); return s; }
int d9(int *p) { int i = 0, s = 0; do { s += p[i]; i++; } while (i < 10); return s; }
int f1(int i, int j) { int s = 0; for (; j < 5; j++) s += z[i][j]; return s; }
int f2(int j) { int i, s = 0; for (i = 0; i < 4; i++) s += z[i][j]; return s; }
void f3(int *p, int n, int v) { int i; for (i = 0; i < n; i++) p[i] = v; }
void f4(int *p, int n, int v) { int i; for (i = 0; i < n; i++) p[i] = v + k; }
void f5(char *p, int n, char v) { int i; for (i = 0; i < n; i++) p[i] = v; }
void f6(long *p, int n) { int i; for (i = 0; i < n; i++) p[i] = 0; }
void f7(long *p, int n) { int i; for (i = 0; i < n; i++) p[i] = 1; }
void f8(int *p) { int i; for (i = 0; i < 10; i++) p[i] = 0; }
void f9(char *p) { int i; for (i = 0; i < 9; i++) p[i] = ' '; }
void h1(int *p, unsigned n) { while (n) { *p++ = 0; n--; } }
void h2(int *p, unsigned n) { while (n--) *p++ = 0; }
void h3(int *p, int *q, int n) { while (n--) *p++ = *q++; }
void h4(int *p, int n) { for (; n > 0; n--) *p++ = 0; }
void h5(int *p, int *q) { while (p < q) *p++ = 0; }
int h6(int *p, int *q) { int s = 0; while (p < q) s += *p++; return s; }
int h7(int *p, int n) { int i, s = 0; for (i = 0; i <= n; i++) s += p[i]; return s; }
int h8(int *p, int n) { int i, s = 0; for (i = 0; i < n - 1; i++) s += p[i]; return s; }
int h9(int *p) { int i, s = 0; for (i = 0; i < k; i++) s += p[i]; return s; }
void i1(int *p) { int i; for (i = 0; i < k; i++) p[i] = 0; }
void i2(int *p, int n) { int i; for (i = 0; i < n; i++) p[i] = p[i] * 2; }
void i3(int *p, int n) { int i; for (i = 0; i < n; i++) if (p[i] < 0) p[i] = -p[i]; }
int i4(int *p, int n) { int i, x = p[0]; for (i = 1; i < n; i++) if (p[i] > x) x = p[i]; return x; }
int i5(int **p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += *p[i]; return s; }
int i6(int n) { int i, s = 0; for (i = 0; i < n; i++) s += t[w[i]]; return s; }
void i7(int n) { int i; for (i = 0; i < n; i++) t[w[i]]++; }
