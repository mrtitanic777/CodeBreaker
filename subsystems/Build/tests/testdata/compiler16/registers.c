/* switches: /AM /G2s /Ox; /AM /G2s /Oxs */
/* Which register a variable gets, variables that hold several values, and what is in one before anything is put there. */
int f(int); long g(int); extern int a, b, c; extern long l; void h(int, int);
int web1(int x) { int v; v = f(x); if (v != 0) { v = f(x + 1); } else v = 0; return v; }
int web2(int x) { int v; v = f(x); if (v == 0) return 0; v = f(3); if (v == 1) return 2; return v; }
void web3(void) { long v; v = g(1); a = (int)v; b = (int)(v >> 16); v = g(2); a = (int)v; b = (int)(v >> 16); }
void dead(void) { long v; v = g(1); }
int dead1(int x) { int v = f(x); f(2); return x; }
int early(int x, int y) { if (x) { f(y); return 1; } if (y) { f(x); return 2; } f(3); f(4); return 0; }
int uses(int x) { if (x == 0) return f(1); h(x, x); return 0; }
int uses2(int x, int y) { if (x == 0) return f(1); h(x, y); return f(y); }
int uses3(int x) { if (x == 5) return 1; if (x == 9) return 2; return 0; }
long keep(long x) { if (x == 0) return g(1); return x; }
void lpair(long x) { if (x == 0) x = 5; l = x; }
int local_far(int _far *p) { if (p[0] == 1 && p[1] == 2) return 1; return 0; }
int far2(int _far *p) { p[0] = 1; p[1] = 2; p[3] = p[2]; return p[4]; }
int glob(void) { int v = a; if (v) { f(v); a = 0; b = 0; c = 0; } return v; }
int shift_or(int n) { return (1L << n) & l ? 1 : 0; }
int two_exits(int *p) { int r; if (*p) r = 1; else r = 0; return r; }
int kept(int x) { int r = 0; if (f(x)) { f(1); r = f(2); if (!r) a--; } return r; }
int r1(int m, int w) { if (m == 5) { f(w); return 1; } if (m == 6) { h(w, 1); return 1; } return 0; }
int r2(int m, int w) { if (m == 5) { f(w); return 1; } if (m == 6) { h(m, 1); return 1; } return 0; }
int r3(int m) { if (m == 5) { k(); return 1; } if (m == 6) { return 3; } return 0; }
int r4(int m) { if (m) f(m); return 0; }
int r5(int m) { if (m == 4) f(m); return 0; }
int r6(int m) { if (m == 4 || m == 9) k(); return 0; }
int r7(int m) { if (m > 4 && m < 9) k(); return 0; }
int r8(int m) { if (m > 4 && m < 9) return a; return 0; }
int r9(int m) { if (m) return m; return a; }
int s1(int m) { a = m; b = m; return 0; }
int s2(int m) { a = m; b = m; k(); return 0; }
int s3(int m) { a = m; f(m); return 0; }
int s4(void) { int v = a; if (v) f(v); return 0; }
int s5(void) { int v = a; if (v == 3 || v == 4) k(); return 0; }
int s6(void) { int v = a; if (v == 3 || v == 4) b = 1; return 0; }
int s7(int m) { h(m, m); return 0; }
int s8(int m, int n) { if (m) h(m, n); if (n) return 1; return 0; }
int s9(int m, int n) { if (m == n) h(m, n); return 0; }
int t1(int m, int n) { if (m == n) a = m + n; return 0; }
int t2(int m, int n) { a = m; b = n; c = m + n; return m; }
int t3(int m, int n) { a = m; b = n; c = m + n; k(); return 1; }
int t4(int m) { P(m, m); return 1; }
int t5(int m) { if (m & 4) a = 1; if (m & 8) b = 2; return 1; }
int t6(int m) { if (m & 4) k(); if (m & 8) b = 2; return 1; }
int u1(int x) { int v; if (x) v = f(x); return v; }
int u2(int x) { int v; if (x) { v = f(x); k(); } return v; }
int u3(void) { int v; if (a) { v = k(); b = 0; k(); } return v; }
