/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern int e0(void); extern int e1(int); extern int e2(int,int); extern int pascal p1(int); extern int g, h, t[]; extern long gl;
void a1(int x) { if (x) e1(1); else e1(2); }
void a2(int x) { if (x) g = 1; else g = 2; }
void a3(int x, int y) { if (x) { h = y; g = 1; } else { t[1] = 5; g = 1; } }
void a4(int x) { if (x) { e0(); g = 3; h = 4; } else { e1(2); g = 3; h = 4; } }
void a5(int x) { if (x) { e0(); g = 3; } else { e1(2); g = 3; } }
void a6(int x) { if (x) { e0(); g++; } else { e1(2); g++; } }
void a7(int x) { if (x) p1(1); else p1(2); }
void a8(int x) { if (x) e0(); else { g = 1; e0(); } }
void a9(int x) { if (x) { e1(2); e0(); } else { g = 1; e0(); } e1(5); }
int b1(int x) { if (x) return e1(1); return e1(2); }
int b2(int x) { if (x) { g = 1; return 5; } h = 2; return 5; }
int b3(int x) { if (x) { g = 1; return g; } h = 2; return g; }
int b4(int x) { if (x == 1) return e1(1); if (x == 2) return e1(2); return e1(3); }
int b5(int x) { if (x == 1) return e2(1, x); if (x == 2) return e2(2, x); return e0(); }
void b6(int x) { if (x == 1) { e1(1); return; } if (x == 2) { e1(2); return; } g = 5; }
void b7(int x) { if (x == 1) { g = 2; e1(1); return; } if (x == 2) { e1(1); return; } g = 5; }
void b8(int x) { switch (x) { case 1: e1(5); break; case 2: e1(6); break; case 7: e2(1,2); break; default: e2(3,4); } }
void b9(int x) { switch (x) { case 1: g = 5; e0(); break; case 2: g = 6; e0(); break; case 7: h = 1; e0(); break; } e1(3); }
int c1(int x) { if (x) { g = 1; h = 2; t[3] = 4; } else { h = 7; t[3] = 4; } return 0; }
int c2(int x) { if (x) { g = x; } else { h = 7; g = x; } return 0; }
int c3(int x) { int a; if (x) { a = e0() + 1; } else { a = e1(3) + 1; } return a; }
int c4(int x) { int a; if (x) { a = e0(); } else { a = e1(3); } e0(); return a; }
int c5(int x) { if (x) { if (g) e1(1); else e1(2); } else e1(3); return 0; }
int c6(int x, int y) { if (x) { e1(4); if (y) return e0(); return e1(9); } e1(3); return e0(); }
void d1(void) { while (e0()) g++; }
void d2(void) { while (g) e0(); }
void d3(int x) { while (x) x = e1(x); }
void d4(int x) { while (e1(x)) g++; }
void d5(int x) { while (e1(3)) g++; }
void d6(void) { while (e2(3, 4)) g++; }
void d7(void) { while (e0() == 3) g++; }
void d8(void) { while (e0() && g) h++; }
void d9(void) { int a; while ((a = e0()) != 0) e1(a); }
void f1(void) { for (; e0(); ) g++; }
void f2(void) { int i; for (i = 0; i < e0(); i++) e1(i); }
void f3(void) { while (p1(4)) g++; }
void f4(void) { while (g < h) e0(); }
void f5(void) { while (gl) e0(); }
void f6(int *p) { while (*p) { e0(); p++; } }
void f7(int *p) { while (p[1] != p[2]) { e0(); p++; } }
void f8(void) { while (t[g]) e0(); }
void f9(void) { while (!e0()) ; }
