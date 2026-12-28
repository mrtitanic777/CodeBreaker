/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
long f(a, p, b) int a; void far *p; int b; { return a + b; }
long pascal g(a, l) int a; long l; { return a + l; }
extern long e(); extern long pascal ep();
long w(char c, int d);
long w(c, d) char c; int d; { return c + d; }
void k1(int x, int y, int z, int v) { f(x, y, z, v); }
void k2(int x, int y) { g(x, y); }
void k3(int x, int y, int z) { g(x, y, z); }
void k4(int x, long y) { g(x, y); }
void k5(int x) { e(x, 3); }
void k6(int x, char y) { ep(x, y); }
void k7(int x, char y) { w(x, y); }
void k8(int x) { g(x, 0L); }
long later(a, l) int a; long l;
{ return l; }
void k9(int x, char y) { later(x, (long)y); }
void k10(long x, int y) { g(x, 5L); w(x, y); }
void k13(void) { g(1, 5); g(1, -1); f(1, 0, 3); }
void k15(int *p) { f(1, p, 2); }
