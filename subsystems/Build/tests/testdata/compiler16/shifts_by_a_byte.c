/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern unsigned e0(void); extern long el(void); extern int cl(int, long, int); extern int pascal pl(int, long);
extern int g;
int c1(int a, int b) { long l; l = el(); return cl(a, l, b); }
int c2(int a, int b) { return cl(a, el(), b); }
int c3(int a) { long l; l = el(); return pl(a, l); }
int c4(int a) { long l = el(); pl(a, l); return 0; }
int c5(int a) { long l; l = el(); return pl(a, l + 1); }
void c6(void) { long l; l = el(); g = (int)l; }
void c7(void) { long l; l = el(); g = (int)(l >> 16); }
int c8(void) { long l; l = el(); return (int)(l >> 16); }
int c9(void) { long l; l = el(); return (int)l; }
int d1(void) { return e0() >> 8; }
int d2(void) { unsigned u = e0(); return u >> 8; }
void d3(void) { g = e0() >> 8; }
char d4(void) { return (char)(e0() >> 8); }
int d5(void) { return (char)(e0() >> 8); }
int d6(void) { unsigned u = e0(); return (unsigned char)(u >> 8) + 1; }
extern int e1(void); extern int t[];
int f1(void) { return e1() >> 8; }
char f2(void) { return (char)(e1() >> 8); }
int f3(int a, int b) { return (a + b) >> 8; }
int f4(unsigned a, unsigned b) { return (a + b) >> 8; }
int f5(unsigned a) { t[a] = a; e0(); t[a + 1] = a >> 8; return a; }
void f6(unsigned *p) { *p = *p >> 8; }
void f7(unsigned *p, unsigned v) { *p = (v * 3) >> 8; p[1] = v >> 8; }
void f8(unsigned v) { cl(v >> 8, 0L, v & 255); }
void f9(unsigned v) { cl((v + 1) >> 8, 0L, (v + 1) & 255); }
int h1(int a) { a >>= 8; return a; }
unsigned h2(unsigned a) { a >>= 8; return a; }
int h3(unsigned a, unsigned b) { return ((a ^ b) >> 8) + (a >> 8); }
int h4(unsigned a, unsigned b) { return (a ^ b) >> 9; }
int h5(unsigned a, unsigned b) { return (a ^ b) << 8; }
