/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int, int); extern int e4(int,int,int,int); extern int g, h;
void a1(int p) { if (p == 0) p = 5; e1(p); }
void a2(int p, int q) { if (p == 0) p = 5; if (q == 0) q = 6; e2(p, q); }
void a3(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e2(p, q); }
int a4(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } return e2(p, q); }
void a5(int p, int q) { if (p == 0 && q == 0) { p = 5; q = g; } e2(p, q); }
void a6(int p, int q, int r, int s) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(r, p, q, s); }
void a7(int p, int q) { if (p == 0 || q == 0) { p = 5; q = 6; } e2(p, q); }
void a8(int p) { if (g == 0) p = 5; e1(p); }
void a9(int p, int q) { if (g == 0) { p = 5; q = 6; } e2(p, q); }
void b1(int p) { if (p == 0) p = 5; h = p; }
void b2(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } g = p; h = q; }
void b3(int p, int q, int r) { if (p == 0) p = 5; if (q == 0) q = 6; if (r == 0) r = 7; e1(p + q + r); }
void b4(int p) { if (p < 3) p = 3; if (p > 9) p = 9; e1(p); }
void b5(int p) { if (p < 3) p = 3; if (p > 9) p = 9; h = p; }
void b6(int p, int q) { if (p == q) p = 5; e2(p, q); }
void b7(int p, int q) { if (p == 0) p = q; e2(p, q); }
void b8(int p) { if (p == 0) p = 5; e1(p); e0(); }
void b9(int p) { e0(); if (p == 0) p = 5; e1(p); }
void c1(int p, int q) { e0(); if (p == 0 && q == 0) { p = 5; q = 6; } e2(p, q); }
void c2(void __far *p) { if (p == 0) p = &g; e2((int)p, 1); }
void c3(int __far *p) { if (p == 0) p = &g; *p = 1; }
void c4(int *p) { if (p == 0) p = &g; *p = 1; }
void c5(int *p) { if (p == 0) p = &g; *p = 1; p[1] = 2; e0(); }
