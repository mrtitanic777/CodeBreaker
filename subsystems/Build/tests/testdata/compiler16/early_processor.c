/* switches: /AM /G0s /Oxs */
extern int g; extern unsigned u; extern char c; extern long gl; extern int e0(void); extern int e1(int); extern int e2(int,int); extern int el(long); extern int ef(char _far *); extern char d[];
int a1(void) { return e1(0); }
int a2(void) { return e1(5); }
int a3(void) { return e1(500); }
int a4(void) { return ef(d); }
int a5(void) { return e2(0, 0); }
int a6(void) { return e2(5, 5); }
int a7(void) { return e2(5, 0); }
int a8(void) { return el(0L); }
int a9(void) { return el(0x50000L); }
int b1(int a) { return a << 1; }
int b2(int a) { return a << 2; }
int b3(int a) { return a << 3; }
int b4(int a) { return a >> 4; }
int b5(unsigned a) { return a >> 8; }
int b6(int a) { return a * 10; }
int b7(int a) { return a * 7; }
int b8(int a) { return a * 100; }
int b9(int a) { return a / 8; }
int c1(int a) { return a / 10; }
int c2(int a) { int v = e1(a); e1(a); return v; }
int c3(int a) { int v[4]; v[0] = a; e1(v[a]); return v[1]; }
int c4(int a) { char v[4]; e2(a, 7); return v[1]; }
int c5(int a) { g = 5; c = 3; return e1((int)&c); }
long c6(long a) { return a << 4; }
long c7(long a) { return a >> 2; }
int _pascal c8(int a) { return e1(a); }
int c9(int a) { g <<= 3; return 0; }
int d1(int a) { c >>= 2; return 0; }
int d2(int a, int b) { return a << b; }
int d3(void) { return e1((int)d); }
int d4(void) { int v; v = e0(); e0(); return v; }
int d5(int a) { return d[a * 4]; }
int d6(int a) { return a % 16; }
int d7(unsigned a) { return a & 0xF0; }
int d8(int a) { if (a) return e1(3); return e2(a, 3); }
int d9(void) { int v = e0(); return e2(v, 5) + v; }
