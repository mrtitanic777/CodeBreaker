/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int,int); extern int g, h, t[];
int a1(int p) { int a; e0(); a = p + 1; t[a] = a; return a; }
int a2(int p) { int a; a = p + 1; t[a] = a; e0(); return 0; }
int a3(int p) { t[p] = p; e0(); return 0; }
int a4(int p) { e0(); t[p] = p; return 0; }
int a5(int p) { if (g) { e1(p); e1(p); } return 0; }
int a6(int p) { if (g) { e1(p); e1(p); e1(p); } return 0; }
int a7(int p) { if (g) e1(p); e1(p); return 0; }
int a8(int p) { if (p) e1(p); return 0; }
int a9(int p) { if (p) return e1(p); return 0; }
int b1(int p) { if (p) e1(p); e1(p); return 0; }
int b2(int p) { e1(p); if (g) e1(p); return 0; }
int b3(int p) { e1(p); if (g) return e1(p); return e0(); }
int b4(int p) { while (e0()) e1(p); return 0; }
int b5(int p) { while (e1(p)) ; return 0; }
int b6(int p) { while (e0()) { e1(p); e1(p); } return 0; }
int b7(int p, int q) { if (e0()) { e1(p); e1(q); } else { e1(q); e1(p); } return 0; }
int b8(int p, int q) { e1(p); e1(q); if (e0()) { e1(p); e1(q); } return 0; }
int b9(int p) { if (g == 1) e1(p); if (g == 2) e1(p); if (g == 3) e1(p); return 0; }
int c1(int p) { switch (g) { case 1: e1(p); break; case 2: e2(p, 1); break; case 3: e2(1, p); break; } return 0; }
int c2(int p) { p = p + 1; e1(p); return p; }
int c3(int p) { if (p == 0) p = 5; e1(p); return p; }
int c4(int p) { if (p == 0) p = e0(); return p; }
int c5(void) { int a; a = 0; if (e0()) a = 1; return a; }
int c6(void) { int a; a = 0; if (e0()) a = e0(); g = a; return 0; }
int c7(void) { int a; a = e0(); if (a) e1(1); return a; }
int c8(void) { int a; a = e0(); if (a) e1(a); return 0; }
int c9(void) { int a; a = e0(); if (a) return e1(a); return 7; }
int d1(int p, int *q) { *q = e1(p); q[1] = e1(p); return 0; }
int d2(int *q) { *q = 1; e0(); return 0; }
int d3(int *q) { *q = 1; e0(); q[1] = 2; return 0; }
int d4(int *q) { *q = 1; q[1] = 2; e0(); return 0; }
int d5(int *q) { e0(); *q = 1; q[1] = 2; return 0; }
int d6(int *q) { int a; a = *q; e0(); return a; }
int d7(int *q) { int a; a = *q; q[1] = a; e0(); return 0; }
