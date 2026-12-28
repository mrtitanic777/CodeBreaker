/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int, int); extern int e3(int,int,int); extern int e4(int,int,int,int); extern int g, h;
void s20c(int p, int v) { if (p == 0) p = 5; e2(p, 1); }
void s21c(int p, int v) { if (p == 0) p = 5; e2(1, p); }
void s30c(int p, int v) { if (p == 0) p = 5; e3(p, 1, 1); }
void s31c(int p, int v) { if (p == 0) p = 5; e3(1, p, 1); }
void s32c(int p, int v) { if (p == 0) p = 5; e3(1, 1, p); }
void s40c(int p, int v) { if (p == 0) p = 5; e4(p, 1, 1, 1); }
void s41c(int p, int v) { if (p == 0) p = 5; e4(1, p, 1, 1); }
void s42c(int p, int v) { if (p == 0) p = 5; e4(1, 1, p, 1); }
void s43c(int p, int v) { if (p == 0) p = 5; e4(1, 1, 1, p); }
void s20g(int p, int v) { if (p == 0) p = 5; e2(p, g); }
void s21g(int p, int v) { if (p == 0) p = 5; e2(g, p); }
void s30g(int p, int v) { if (p == 0) p = 5; e3(p, g, g); }
void s31g(int p, int v) { if (p == 0) p = 5; e3(g, p, g); }
void s32g(int p, int v) { if (p == 0) p = 5; e3(g, g, p); }
void s40g(int p, int v) { if (p == 0) p = 5; e4(p, g, g, g); }
void s41g(int p, int v) { if (p == 0) p = 5; e4(g, p, g, g); }
void s42g(int p, int v) { if (p == 0) p = 5; e4(g, g, p, g); }
void s43g(int p, int v) { if (p == 0) p = 5; e4(g, g, g, p); }
void s20v(int p, int v) { if (p == 0) p = 5; e2(p, v); }
void s21v(int p, int v) { if (p == 0) p = 5; e2(v, p); }
void s30v(int p, int v) { if (p == 0) p = 5; e3(p, v, v); }
void s31v(int p, int v) { if (p == 0) p = 5; e3(v, p, v); }
void s32v(int p, int v) { if (p == 0) p = 5; e3(v, v, p); }
void s40v(int p, int v) { if (p == 0) p = 5; e4(p, v, v, v); }
void s41v(int p, int v) { if (p == 0) p = 5; e4(v, p, v, v); }
void s42v(int p, int v) { if (p == 0) p = 5; e4(v, v, p, v); }
void s43v(int p, int v) { if (p == 0) p = 5; e4(v, v, v, p); }
void d201(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e2(p, q); }
void d210(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e2(q, p); }
void d301(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e3(p, q, 1); }
void d302(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e3(p, 1, q); }
void d310(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e3(q, p, 1); }
void d312(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e3(1, p, q); }
void d320(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e3(q, 1, p); }
void d321(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e3(1, q, p); }
void d401(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(p, q, 1, 1); }
void d402(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(p, 1, q, 1); }
void d403(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(p, 1, 1, q); }
void d410(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(q, p, 1, 1); }
void d412(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(1, p, q, 1); }
void d413(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(1, p, 1, q); }
void d420(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(q, 1, p, 1); }
void d421(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(1, q, p, 1); }
void d423(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(1, 1, p, q); }
void d430(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(q, 1, 1, p); }
void d431(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(1, q, 1, p); }
void d432(int p, int q) { if (p == 0 && q == 0) { p = 5; q = 6; } e4(1, 1, q, p); }
