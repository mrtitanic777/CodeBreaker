/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int,int); extern int _pascal p2(int,int); extern int g, h, k; extern unsigned gu;
int a1(int n) { int v = e0(); return v < n ? 5 : 6; }
int a2(int n) { int v = g; if (v < n) return 5; return 6; }
int a3(int n) { if (g < n) return 5; return 6; }
int a4(int n) { if (n < g) return 5; return 6; }
int a5(int n) { int v = g * 3; if (v < n) return 5; return 6; }
int a6(int n) { if (n < g * 3) return 5; return 6; }
int a7(int n) { if (n < e0()) return 5; return 6; }
int a8(int n) { if (e0() < n) return 5; return 6; }
int a9(int n) { if (g < e0()) return 5; return 6; }
int b1(int n) { if (e0() < g) return 5; return 6; }
int b2(int n) { int v = e0(); if (g < v) return 5; return 6; }
int b3(int n) { int v = e0(); if (v < g) return 5; return v; }
int b4(int n) { int v = e0(); if (g < v) return 5; return v; }
int b5(int *p) { int v = e0(); if (*p < v) return 5; return v; }
int b6(int *p) { int v = e0(); if (v < *p) return 5; return v; }
int b7(int n) { int v = e0(); n = e1(v); if (v < n) return 5; return v; }
int b8(int n) { int i; for (i = 0; i < n; i++) e1(i); return 0; }
int b9(int a, int b) { p2(a, b); return p2(a, b); }
int c1(int a, int b) { p2(a, b); return p2(b, a); }
int c2(int a, int b, int c) { e2(a, b); e1(c); e2(a, b); return e1(c); }
int c3(int a, int b) { e1(a); e1(b); e1(a); return e1(b); }
int c4(int a, int b) { e1(b); e1(a); e1(a); return e1(b); }
int c5(int a, int b) { if (e2(a, b)) return e2(a, b); return 0; }
int c6(int n) { if (e0() == n) return 5; return 6; }
int c7(int n) { if (n == e0()) return 5; return 6; }
int c8(int n) { if (g + 1 == n) return 5; return 6; }
int c9(int n) { if (n == g + 1) return 5; return 6; }
int d1(int n) { int v = e0(); if (v == 0) return 0; return v; }
int d2(int n) { if (e0() == 0) return 0; return e1(n); }
int d3(int n) { if (g == 0) return 0; return e1(n); }
int d4(int n) { if (n == 0) return 0; return e1(n); }
int d5(int n) { if (e0() != 0) return e1(n); return 0; }
int d6(int n) { int v = e1(n); if (v == 5) return 5; return e1(n); }
int d7(int n) { if (e1(n)) { if (e0() == 0) return 0; g = 3; } return 5; }
