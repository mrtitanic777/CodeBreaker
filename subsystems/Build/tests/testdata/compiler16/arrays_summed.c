/* switches: /AM /G2s /Oxs */
extern int g, k, m, t[20], w[20];
int a1(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i]; return s; }
int a2(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i]; return s + 1; }
void a3(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i]; k = s; }
void a4(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i]; if (n) k = s; }
int a5(int *p, int n, int s) { int i; for (i = 0; i < n; i++) s += p[i]; return s; }
int a6(int *p, int n) { int i, s = 1; for (i = 0; i < n; i++) s += p[i]; return s; }
int a7(int *p, int n) { int i, s; s = k; for (i = 0; i < n; i++) s += p[i]; return s; }
int a8(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s = p[i]; return s; }
int a9(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s ^= p[i]; return s; }
int b1(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s = p[i] + s * 2; return s; }
int b2(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) { s += p[i]; k = s; } return s; }
int b3(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) { s += p[i]; s ^= k; } return s; }
int b4(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) { s += p[i]; m = 1; } return s; }
int b5(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) { s += k; p[i] = 0; } return s; }
int b6(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) { s++; p[i] = 0; } return s; }
int b7(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) { s += p[i]; p[i] = 0; } return s; }
int b8(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) { p[i] = 0; s += p[i]; } return s; }
int b9(int *p, int n) { int i, s = 0, r = 0; for (i = 0; i < n; i++) { s += p[i]; r += s; } return r; }
int c1(int *p, int n) { int i, s = 0; if (n > 0) for (i = 0; i < 20; i++) s += p[i]; return s; }
int c2(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) { if (k) m = 1; s += p[i]; } return s; }
int c3(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) { s += p[i]; if (k) m = 1; } return s; }
int c4(int n) { int i, s = 0; for (i = 0; i < n; i++) s += k; return s; }
int c5(int n) { int i, s = 1; for (i = 0; i < n; i++) s ^= k; return s; }
int c6(int n) { int i, s = 1; for (i = 0; i < n; i++) { s ^= k; k = m; } return s; }
int c7(int n, int a) { int i, s = 1; for (i = 0; i < n; i++) { s ^= k; a += s; } return a; }
int c8(int *p, int n) { int i; for (i = 0; i < n; i++) k += p[i]; return n; }
int c9(int *p, int n) { int i, s = 0; for (i = 0; i < n; i++) s += p[i]; return s + n; }
