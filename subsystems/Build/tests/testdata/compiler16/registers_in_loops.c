/* switches: /AM /G2s /Oxs; /AM /G2sw /Ox; /AS /G3s /Oxs */
/* Registers in loops that call nothing. */
extern int g, k, m; extern unsigned u; extern char c; extern long l;
void a1(int a) { while (g) k = a; }
void a2(int a) { while (g) { k = a; m = a; } }
void a3(int a) { while (g) k += a; }
void a4(int a, int b) { while (g) { k = a; m = b; } }
void a5(int a, int b) { while (g) { k += a; m += b; } }
void a6(int a, int b, int d) { while (g) { k += a; m += b; g += d; } }
void a7(int a) { k = a; while (g) m = a; }
void a8(int a) { while (g) m = a; k = a; }
void a9(int a) { while (g) { if (k) m = a; } }
void b1(int a) { while (g) { if (k) m = a; else k = a; } }
int b2(int a) { while (g) a++; return a; }
int b3(int a) { while (g) a += k; return a; }
int b4(int a, int b) { while (g) { a += k; b += a; } return b; }
int b5(int a, int b) { while (a) { a -= b; } return a; }
int b6(int a, int b) { while (a != b) { if (a > b) a -= b; else b -= a; } return a; }
int b7(int n) { int s = 0; while (n) { s += n; n--; } return s; }
int b8(int n) { int s = 0; while (n) { s ^= n; n >>= 1; } return s; }
int b9(int n) { int s = 0; while (n) { s += n & 1; n = n >> 1; } return s; }
int d1(int n) { int s = 1; while (n) { s = s * n; n--; } return s; }
int d2(int n, int d) { int s = 0; while (n) { s += n / d; n--; } return s; }
int d3(int n, int d) { int s = 0; while (n) { s += n % 10; n /= 10; } return s; }
int d4(int n) { int s = 0; while (n) { s = s * 10 + n; n--; } return s; }
int d5(int n) { int s = 0; while (n) { s += n << 2; n--; } return s; }
int d6(int n, int b) { int s = 0; while (n) { s += n << b; n--; } return s; }
int d7(int n) { int s = 0, t = 1; while (n) { s += t; t += s; n--; } return s; }
int d8(int n) { int s = 0, t = 1, v = 2; while (n) { s += t; t += v; v += s; n--; } return s; }
int d9(int n) { int s = 0, t = 1, v = 2, w = 3; while (n) { s += t; t += v; v += w; w += s; n--; } return s; }
int e1(int *p) { int s = 0; while (*p) { s += *p; p++; } return s; }
int e2(int *p, int n) { int s = 0; while (n) { s += *p; p++; n--; } return s; }
void e3(int *p, int *q) { while (*q) { *p = *q; p++; q++; } }
void e4(int *p, int *q, int n) { while (n) { *p = *q; p++; q++; n--; } }
int e5(int *p, int *q, int n) { int s = 0; while (n) { s += *p * *q; p++; q++; n--; } return s; }
int e6(char *p) { int s = 0; while (*p) { s += *p; p++; } return s; }
int e7(unsigned char *p) { int s = 0; while (*p) { s += *p; p++; } return s; }
void e8(char *p, char *q) { while (*q) { *p = *q; p++; q++; } }
void e9(char *p, int n) { while (n) { *p = 0; p++; n--; } }
void f1(char *p, char v, int n) { while (n) { *p = v; p++; n--; } }
void f2(int *p, int v, int n) { while (n) { *p = v; p++; n--; } }
int f3(char *p, char v) { int n = 0; while (*p) { if (*p == v) n++; p++; } return n; }
int f4(int *p, int v) { int n = 0; while (*p) { if (*p == v) n++; p++; } return n; }
void f5(char *p) { while (*p) { if (*p >= 'a' && *p <= 'z') *p -= 32; p++; } }
void f6(int *p, int n) { int t; while (n) { t = *p; *p = p[1]; p[1] = t; p += 2; n--; } }
int f7(int _far *p) { int s = 0; while (*p) { s += *p; p++; } return s; }
void f8(char _far *p, char _far *q) { while (*q) { *p = *q; p++; q++; } }
int f9(char _far *p) { int s = 0; while (*p) { s += *p; p++; } return s; }
struct n { int v; struct n *next; }; struct fn { int v; struct fn _far *next; };
int h1(struct n *p) { int s = 0; while (p) { s += p->v; p = p->next; } return s; }
int h2(struct n *p, int v) { while (p) { if (p->v == v) return 1; p = p->next; } return 0; }
int h3(struct n *p) { int m = 0; while (p) { if (p->v > m) m = p->v; p = p->next; } return m; }
struct n *h4(struct n *p) { struct n *r = 0, *t; while (p) { t = p->next; p->next = r; r = p; p = t; } return r; }
int h5(struct fn _far *p) { int s = 0; while (p) { s += p->v; p = p->next; } return s; }
int h6(int n) { int a = 0, b = 1, t; while (n) { t = a + b; a = b; b = t; n--; } return a; }
int h7(int n, int d) { int r = 0; while (n >= d) { n -= d; r++; } return r; }
int h8(unsigned n) { int r = 0; do { r++; n >>= 4; } while (n); return r; }
int h9(int n) { int r = 0; do { r += n; n -= 3; } while (n > 0); return r; }
int i1(int n) { int i, j, s = 0; for (i = 0; i < n; i++) for (j = 0; j < i; j++) s += j; return s; }
int i2(int n) { int i, j, s = 0; for (i = 0; i < n; i++) for (j = i; j < n; j++) s += i ^ j; return s; }
int i3(int n) { int i, s = 0; for (i = n; i > 0; i -= 2) s += i; return s; }
int i4(int n, int d) { int i, s = 0; for (i = 0; i < n; i += d) s += i; return s; }
int i5(int n) { int i, s = 0; for (i = 0; i < n; i++) if (i & 1) s += i; return s; }
int i6(int n) { int i, s = 0; for (i = 0; i < n; i++) { if (i == k) continue; s += i; } return s; }
int i7(int n) { int i; for (i = 0; i < n; i++) if (i * i > n) break; return i; }
