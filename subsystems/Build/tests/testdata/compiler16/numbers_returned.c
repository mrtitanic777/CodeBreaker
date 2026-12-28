/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern int e0(void); extern int g; extern long gl; extern char gc;
int a1(int a) { if (a) return 3; return 4; }
int a2(int a) { if (a) return 1; return 0; }
int a3(int a) { if (a == 0) return 1; return 0; }
int a4(void) { if (e0()) return 3; return 4; }
int a5(void) { if (e0()) return 1; return 0; }
int a6(void) { if (e0() == 0) return 1; return 0; }
int a7(void) { if (e0() == 5) return 1; return 0; }
int a8(int a) { if (a == 5) return 1; return 0; }
int a9(int a) { if (a > 5) return 1; return 0; }
int b1(unsigned a) { if (a > 5) return 1; return 0; }
int b2(unsigned a) { if (a < 5) return 7; return 2; }
int b3(int a) { return a ? 10 : 20; }
int b4(int a) { int r; if (a) r = 3; else r = 9; return r; }
void b5(int a) { if (a) g = 3; else g = 9; }
int b6(void) { return e0() ? 0 : 1; }
int b7(void) { return !e0(); }
int b8(void) { return e0() != 0; }
int b9(void) { if (gl) return 1; return 0; }
int c1(void) { if (gc) return 1; return 0; }
int c2(int a, int b) { if (a && b) return 1; return 0; }
int c3(int a) { if (a & 4) return 1; return 0; }
int c4(int a) { if (a & 4) return 5; return 9; }
int c5(int a) { if (a) return -1; return 0; }
int c6(int a) { if (a) return 0; return -1; }
