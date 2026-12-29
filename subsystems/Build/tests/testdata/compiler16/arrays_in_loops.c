/* switches: /AM /G2s /Oxs; /AM /G2sw /Ox */
extern int g, k, t[20], w[20]; extern char c[20];
int a1(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i]; return s; }
int a2(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i] * i; return s; }
int a3(int *p) { int i, s = 0; for (i = 0; i < 10; i++) s += p[i]; return s; }
int a4(void) { int i, s = 0; for (i = 0; i < 10; i++) s += t[i]; return s; }
int a5(int n) { int i, s = 0; for (i = 0; i < n; i++) s += t[i]; return s; }
void a6(int *p, int n) { int i; for (i = 0; i < n; i++) p[i] = i; }
void a7(int *p, int n) { int i; for (i = 0; i < n; i++) p[i] = k; }
void a8(int *p, int n) { int i; for (i = 0; i < n; i++) p[i]++; }
void a9(int *p, int n) { int i; for (i = 0; i < n; i++) p[i] += k; }
void b1(int *p, int *q, int n) { int i; for (i = 0; i < n; i++) p[i] = q[i]; }
void b2(int *p, int *q, int n) { int i; for (i = 0; i < n; i++) p[i] += q[i]; }
int b3(int *p, int *q, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i] * q[i]; return s; }
void b4(void) { int i; for (i = 0; i < 20; i++) t[i] = w[i]; }
void b5(void) { int i; for (i = 0; i < 20; i++) t[i] = i; }
void b6(void) { int i; for (i = 0; i < 20; i++) t[i] = k; }
void b7(void) { int i; for (i = 0; i < 20; i++) c[i] = 0; }
void b8(char *p, int n) { int i; for (i = 0; i < n; i++) p[i] = 0; }
void b9(char *p, char *q, int n) { int i; for (i = 0; i < n; i++) p[i] = q[i]; }
int c1(int *p, int n) { int i; for (i = 0; i < n; i++) if (p[i] == k) return i; return -1; }
int c2(int *p, int n) { int i; for (i = 0; i < n; i++) if (p[i] == k) break; return i; }
int c3(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) if (p[i] > 0) s++; return s; }
int c4(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) if (p[i] > 0) s += p[i]; return s; }
int c5(int *p, int n) { int i, s = 0; for (i = n - 1; i >= 0; i--) s += p[i]; return s; }
int c6(int *p, int n) { int i, s = 0; for (i = 1; i < n; i++) s += p[i]; return s; }
int c7(int *p, int n) { int i, s = 0; for (i = 0; i < n; i += 2) s += p[i]; return s; }
int c8(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i] - p[i + 1]; return s; }
int c9(int *p, int n, int j) { int i, s = 0; for (i = 0; i < n; i++) s += p[i + j]; return s; }
int d1(int _far *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i]; return s; }
void d2(int _far *p, int n) { int i; for (i = 0; i < n; i++) p[i] = 0; }
void d3(int _far *p, int _far *q, int n) { int i; for (i = 0; i < n; i++) p[i] = q[i]; }
void d4(char _far *p, int n) { int i; for (i = 0; i < n; i++) p[i] = 0; }
int d5(char *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i]; return s; }
int d6(unsigned char *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i]; return s; }
struct r { int a, b, d; };
int d7(struct r *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i].b; return s; }
int d8(struct r *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i].b + p[i].a; return s; }
void d9(struct r *p, int n) { int i; for (i = 0; i < n; i++) { p[i].a = 0; p[i].b = 1; p[i].d = 2; } }
long e1(long *p, int n) { int i; long s = 0; for (i = 0; i < n; i++) s += p[i]; return s; }
int e2(int *p, unsigned n) { unsigned i; int s = 0; for (i = 0; i < n; i++) s += p[i]; return s; }
extern int f(int);
int e3(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += f(p[i]); return s; }
void e4(int n) { int i; for (i = 0; i < n; i++) f(t[i]); }
void e5(int *p, int n) { int i; for (i = 0; i < n; i++) p[i] = f(i); }
