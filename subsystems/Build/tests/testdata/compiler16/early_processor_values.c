/* switches: /AM /G0s /Oxs */
extern int g; extern unsigned u; extern char c; extern unsigned char uc; extern long gl; extern int e0(void); extern int e1(int); extern int e2(int,int); extern int el(long); extern int ef(char _far *); extern char d[];
struct S { int a, b, c, d, e, f, g, h; }; extern struct S s, t;
int a1(int a) { return a >> 1; }
int a2(int a) { return a >> 2; }
int a3(unsigned a) { return a >> 2; }
int a4(unsigned a) { return a >> 3; }
int a5(int a) { return a << 4; }
int a6(int a) { return a << 8; }
int a7(int a) { return a << 9; }
int a8(int a) { g <<= 1; return 0; }
int a9(int a) { g <<= 2; return 0; }
int b1(int a) { g >>= 2; return 0; }
int b2(int a) { c <<= 1; return 0; }
int b3(int a) { c <<= 2; return 0; }
int b4(int a) { uc >>= 4; return 0; }
int b5(int a) { return a * 3; }
int b6(int a) { return a * 5; }
int b7(int a) { return a * -1; }
int b8(int a) { return a * 9 + 1; }
int b9(int a) { return a * 1000; }
int c1(int a) { return a * a; }
int c2(int a) { return a / 2; }
int c3(int a) { return a / 4; }
int c4(int a) { return a / 16; }
int c5(int a) { return a % 2; }
int c6(int a) { return a % 256; }
int c7(char *p, char *q) { while (*p) *q++ = *p++; return 5; }
int c8(char *p, char *q) { int n = 0; while (*p++) n += *q++; return n; }
int c9(int a) { int v; int w; g = a; v = a + 3; w = a * a; u = v * w; return v + w; }
int d1(int a) { s = t; return 0; }
int d2(int a) { return a ? 5 : 1000; }
int d3(int a, int b) { return e2(a << 3, b >> 3); }
int d4(int a, int b) { return e2(5, a + b); }
int d5(int a, int b) { return e2(a + b, 5); }
int d6(int a) { e1(5); return e2(6, a); }
int d7(char _far *p) { return ef(p + 5); }
int d8(int a) { return el((long)a); }
int d9(int a) { return el(-1L); }
int e3(int a) { return el(0x12345678L); }
int e4(int a) { return el(5L); }
int e5(int a) { return ef("abc"); }
int e6(int a) { switch (a) { case 1: return 7; case 2: return e1(9); case 3: return e1(10); case 4: return e0(); case 5: return 77; } return 3; }
int e7(int a) { int i; for (i = 0; i < 10; i++) e1(i); return 0; }
int e8(int a) { char b[10]; b[0] = a; return ef(b); }
int e9(int a, int b, int x) { e2(1, 2); e2(1, 3); return e2(3, 1); }
long f1(int a) { return (long)a * 10; }
long f2(long a) { return a * 10; }
long f3(long a) { return a / 10; }
int f4(int a) { return d[(a << 3) + 5]; }
int f5(int a) { return s.b * 8 + a; }
int f6(int a, int b) { return (a << 5) | (b >> 2); }
