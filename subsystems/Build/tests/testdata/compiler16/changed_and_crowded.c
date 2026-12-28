/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int, int); extern int e3(int,int,int); extern int e4(int,int,int,int); extern int e5(int,int,int,int,int); extern int g, h;
void s10(int p) { if (p == 0) p = 5; e1(p); }
void t10(int p) { if (p == 0) { p = 5; } e1(p); }
void f10(int p) { if (g == 0) { p = 5; } e1(p); }
void s11(int p, int u) { if (p == 0) p = 5; e2(p, u); }
void s11b(int p, int u) { if (p == 0) p = 5; e2(u, p); }
void s11a(int p, int u) { if (p == 0) p = 5; e1(p + u); }
void t11(int p, int u) { if (p == 0) { p = 5; } e2(p, u); }
void t11b(int p, int u) { if (p == 0) { p = 5; } e2(u, p); }
void t11a(int p, int u) { if (p == 0) { p = 5; } e1(p + u); }
void f11(int p, int u) { if (g == 0) { p = 5; } e2(p, u); }
void f11b(int p, int u) { if (g == 0) { p = 5; } e2(u, p); }
void f11a(int p, int u) { if (g == 0) { p = 5; } e1(p + u); }
void s12(int p, int u, int v) { if (p == 0) p = 5; e3(p, u, v); }
void s12b(int p, int u, int v) { if (p == 0) p = 5; e3(u, v, p); }
void s12a(int p, int u, int v) { if (p == 0) p = 5; e1(p + u + v); }
void t12(int p, int u, int v) { if (p == 0) { p = 5; } e3(p, u, v); }
void t12b(int p, int u, int v) { if (p == 0) { p = 5; } e3(u, v, p); }
void t12a(int p, int u, int v) { if (p == 0) { p = 5; } e1(p + u + v); }
void f12(int p, int u, int v) { if (g == 0) { p = 5; } e3(p, u, v); }
void f12b(int p, int u, int v) { if (g == 0) { p = 5; } e3(u, v, p); }
void f12a(int p, int u, int v) { if (g == 0) { p = 5; } e1(p + u + v); }
void s20(int p, int q) { if (p == 0) p = 5; if (q == 0) q = 6; e2(p, q); }
void s20a(int p, int q) { if (p == 0) p = 5; if (q == 0) q = 6; e1(p + q); }
void t20(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e2(p, q); }
void t20a(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e1(p + q); }
void f20(int p, int q) { if (g == 0) { p = 5; q = 6; } e2(p, q); }
void f20a(int p, int q) { if (g == 0) { p = 5; q = 6; } e1(p + q); }
void s21(int p, int q, int u) { if (p == 0) p = 5; if (q == 0) q = 6; e3(p, q, u); }
void s21b(int p, int q, int u) { if (p == 0) p = 5; if (q == 0) q = 6; e3(u, p, q); }
void s21a(int p, int q, int u) { if (p == 0) p = 5; if (q == 0) q = 6; e1(p + q + u); }
void t21(int p, int q, int u) { if (p == 0 && q == 0) { p = 5; q = 6; } e3(p, q, u); }
void t21b(int p, int q, int u) { if (p == 0 && q == 0) { p = 5; q = 6; } e3(u, p, q); }
void t21a(int p, int q, int u) { if (p == 0 && q == 0) { p = 5; q = 6; } e1(p + q + u); }
void f21(int p, int q, int u) { if (g == 0) { p = 5; q = 6; } e3(p, q, u); }
void f21b(int p, int q, int u) { if (g == 0) { p = 5; q = 6; } e3(u, p, q); }
void f21a(int p, int q, int u) { if (g == 0) { p = 5; q = 6; } e1(p + q + u); }
void s22(int p, int q, int u, int v) { if (p == 0) p = 5; if (q == 0) q = 6; e4(p, q, u, v); }
void s22b(int p, int q, int u, int v) { if (p == 0) p = 5; if (q == 0) q = 6; e4(u, v, p, q); }
void s22a(int p, int q, int u, int v) { if (p == 0) p = 5; if (q == 0) q = 6; e1(p + q + u + v); }
void t22(int p, int q, int u, int v) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(p, q, u, v); }
void t22b(int p, int q, int u, int v) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(u, v, p, q); }
void t22a(int p, int q, int u, int v) { if (p == 0 && q == 0) { p = 5; q = 6; } e1(p + q + u + v); }
void f22(int p, int q, int u, int v) { if (g == 0) { p = 5; q = 6; } e4(p, q, u, v); }
void f22b(int p, int q, int u, int v) { if (g == 0) { p = 5; q = 6; } e4(u, v, p, q); }
void f22a(int p, int q, int u, int v) { if (g == 0) { p = 5; q = 6; } e1(p + q + u + v); }
void s30(int p, int q, int r) { if (p == 0) p = 5; if (q == 0) q = 6; if (r == 0) r = 7; e3(p, q, r); }
void s30a(int p, int q, int r) { if (p == 0) p = 5; if (q == 0) q = 6; if (r == 0) r = 7; e1(p + q + r); }
void t30(int p, int q, int r) { if (p == 0 && q == 0 && r == 0) { p = 5; q = 6; r = 7; } e3(p, q, r); }
void t30a(int p, int q, int r) { if (p == 0 && q == 0 && r == 0) { p = 5; q = 6; r = 7; } e1(p + q + r); }
void f30(int p, int q, int r) { if (g == 0) { p = 5; q = 6; r = 7; } e3(p, q, r); }
void f30a(int p, int q, int r) { if (g == 0) { p = 5; q = 6; r = 7; } e1(p + q + r); }
void s31(int p, int q, int r, int u) { if (p == 0) p = 5; if (q == 0) q = 6; if (r == 0) r = 7; e4(p, q, r, u); }
void s31b(int p, int q, int r, int u) { if (p == 0) p = 5; if (q == 0) q = 6; if (r == 0) r = 7; e4(u, p, q, r); }
void s31a(int p, int q, int r, int u) { if (p == 0) p = 5; if (q == 0) q = 6; if (r == 0) r = 7; e1(p + q + r + u); }
void t31(int p, int q, int r, int u) { if (p == 0 && q == 0 && r == 0) { p = 5; q = 6; r = 7; } e4(p, q, r, u); }
void t31b(int p, int q, int r, int u) { if (p == 0 && q == 0 && r == 0) { p = 5; q = 6; r = 7; } e4(u, p, q, r); }
void t31a(int p, int q, int r, int u) { if (p == 0 && q == 0 && r == 0) { p = 5; q = 6; r = 7; } e1(p + q + r + u); }
void f31(int p, int q, int r, int u) { if (g == 0) { p = 5; q = 6; r = 7; } e4(p, q, r, u); }
void f31b(int p, int q, int r, int u) { if (g == 0) { p = 5; q = 6; r = 7; } e4(u, p, q, r); }
void f31a(int p, int q, int r, int u) { if (g == 0) { p = 5; q = 6; r = 7; } e1(p + q + r + u); }
void s32(int p, int q, int r, int u, int v) { if (p == 0) p = 5; if (q == 0) q = 6; if (r == 0) r = 7; e5(p, q, r, u, v); }
void s32b(int p, int q, int r, int u, int v) { if (p == 0) p = 5; if (q == 0) q = 6; if (r == 0) r = 7; e5(u, v, p, q, r); }
void s32a(int p, int q, int r, int u, int v) { if (p == 0) p = 5; if (q == 0) q = 6; if (r == 0) r = 7; e1(p + q + r + u + v); }
void t32(int p, int q, int r, int u, int v) { if (p == 0 && q == 0 && r == 0) { p = 5; q = 6; r = 7; } e5(p, q, r, u, v); }
void t32b(int p, int q, int r, int u, int v) { if (p == 0 && q == 0 && r == 0) { p = 5; q = 6; r = 7; } e5(u, v, p, q, r); }
void t32a(int p, int q, int r, int u, int v) { if (p == 0 && q == 0 && r == 0) { p = 5; q = 6; r = 7; } e1(p + q + r + u + v); }
void f32(int p, int q, int r, int u, int v) { if (g == 0) { p = 5; q = 6; r = 7; } e5(p, q, r, u, v); }
void f32b(int p, int q, int r, int u, int v) { if (g == 0) { p = 5; q = 6; r = 7; } e5(u, v, p, q, r); }
void f32a(int p, int q, int r, int u, int v) { if (g == 0) { p = 5; q = 6; r = 7; } e1(p + q + r + u + v); }
