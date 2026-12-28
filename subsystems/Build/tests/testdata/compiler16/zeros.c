/* switches: /AM /G2sw /Ox */
extern int g, k, m; extern char c; extern int h(void); extern int f(int); extern int _far *fp;
void a1(int x) { if (x == 0) { g = 0; } }
void a2(int x) { if (x == 0) { if (k == 0) m = 1; } }
void a3(int x, int y) { if (x == 0 && y == 0) m = 1; }
void a4(int x) { if (!x) f(0); }
void a5(void) { if (h() == 0) g = 0; }
void a6(void) { if (h() == 0) { if (k == 0) m = 1; } }
int a7(int x) { int i = 0; if (x) i = f(x); g = 0; return i; }
int a8(int x) { int i = 0; if (k == 0) i = f(x); return i; }
void a9(void) { g = 0; if (k == 0) m = 1; }
void b1(void) { g = 0; k = 0; m = 0; }
void b2(void) { g = 0; h(); k = 0; }
void b3(int x) { if (x) g = 1; else k = 0; }
void b4(int x) { if (h() == 0) c = 0; }
void b5(int x) { if (h() == 0) f(0); }
void b6(void) { if (h() == 0) *fp = 0; }
void b7(int x) { if (x == 1) g = 1; }
void b8(void) { if (h() == 1) g = 1; }
void b9(void) { if (h() == 5) { g = 5; k = 5; } }
void c1(void) { if (g == 0) k = 0; }
int c2(void) { if (h() == 0) return 0; return 4; }
void c3(void) { g = 7; k = 7; }
void c4(void) { g = 0; f(0); }
void c5(void) { g = 3; f(3); }
int c6(int x) { int i = 0; if (c == 0) i = f(x); return i; }
void c7(int x, int y) { if (x) g = 1; if (y) k = 0; m = 0; }
