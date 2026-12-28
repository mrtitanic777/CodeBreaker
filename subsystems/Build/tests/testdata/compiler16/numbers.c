/* switches: /AM /G2sw /Ox */
extern int g, k, m; extern char c, d; extern int h(void); extern int f(int); extern int f2(int, int); extern int _far *fp;
void a1(void) { g = 0; k = 1; m = 0; }
void a2(void) { f2(0, 0); }
void a3(void) { f2(300, 300); }
void a4(void) { g = 3; h(); k = 3; }
void a5(void) { c = 5; d = 5; }
void a6(void) { c = 0; d = 0; }
void a7(void) { g = 7; if (k == 7) m = 1; }
void a8(int x) { g = 7; if (x) k = 7; }
void a9(void) { f(300); g = 300; }
void b1(void) { g = 7; k = f(7); }
int b2(void) { g = 7; return 7; }
int b3(void) { g = 0; return 0; }
void b4(void) { g = 1; k = 1; }
void b5(void) { g = -1; k = -1; }
void b6(int *p) { p[0] = 4; p[1] = 4; }
void b7(int *p) { p[0] = 0; p[1] = 4; }
void b8(void) { g = 2; k = 3; m = 2; }
void b9(void) { f2(g = 4, 4); }
void c1(void) { c = 7; g = 7; }
void c2(void) { if (h() == 0) c = 0; }
void c3(int x) { if (h() != 0) g = 1; else k = 0; }
void c4(void) { if (h() == 0) f2(0, 1); }
int c5(void) { if (h() == 3) return 3; return 9; }
void c6(int x) { if (h() == 0) { h(); g = 0; } }
void c7(int x) { int i = f(x); if (i == 0) { h(); g = i; k = 0; } f(i); }
void c8(void) { if (h() == 256) g = 1; }
void c9(void) { if (h() == -1) g = 1; }
void d1(void) { int i = h(); if (i == 1) g = 1; k = i; }
void d2(void) { switch (h()) { case 1: g = 1; break; case 2: g = 5; } }
