/* switches: /AM /G2s /Oxs */
extern int g, h; extern int e0(void); extern int e1(int); extern long gl; extern int _pascal p1(int); extern unsigned gu;
int a1(void) { return -g > 5; }
int a2(void) { if (-g == 5) return 1; return 2; }
int a3(void) { if (-g) return 1; return 2; }
int a4(void) { if (-g < -h) return 1; return 2; }
int a5(int a) { return a - a; }
int a6(void) { return g - g; }
int a7(int a) { return (a + g) - (a + g); }
int a8(int a) { return a ^ a; }
int a9(int a) { if (a == a) return 5; return 6; }
int b1(void) { if (~g == 5) return 1; return 2; }
int b2(void) { if (~g) return 1; return 2; }
int b3(void) { if (-gl < 0) return 1; return 2; }
int b4(void) { if (g + 5 == 7) return 1; return 2; }
int b5(void) { if (g + 5 < 7) return 1; return 2; }
int b6(void) { if (g - h == 0) return 1; return 2; }
int b7(void) { if (g - h) return 1; return 2; }
int b8(void) { if (g - h < 0) return 1; return 2; }
int b9(int a) { return a & a; }
int c1(int a) { return a / a; }
int c2(void) { if (gu == 0) { gu = p1(h); if (gu < 0x21) { gu = 0; return 0; } h = p1(gu); } return 1; }
int c3(int a) { if (gu == 0) { a = p1(h); gu = a; if (a < 0x21) { gu = 0; return 0; } h = p1(a); } return 1; }
int c4(int a) { if (gu == 0) { a = p1(h); gu = a; if ((unsigned)a < 0x21) { gu = 0; return 0; } h = p1(a); } return 1; }
int c5(int a) { a = p1(h); if (a < 0x21) { gu = 0; return 0; } gu = a; h = p1(a); return 1; }
int c6(int a) { a = p1(h); gu = a; h = p1(a); return 1; }
