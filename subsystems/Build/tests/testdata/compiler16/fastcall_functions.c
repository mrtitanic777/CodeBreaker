/* switches: /AM /G2sw /Ox; /AM /G3s /Oxs; /AS /G2s /Ox */
/* _fastcall functions: what arrives in registers stays there or goes into the frame; what arrives on the stack is taken off. */
#define F _near _fastcall
extern int g; extern int F f1(int);
int F k1(a) int a; { return a + g; }
int F k2(c, b) char c; int b; { g = c; return b; }
int F k3(p, c, l) int *p; char c; long l; { *p = c; return (int)l; }
int F k4(a, b) { return a - b; }
int F k5(c, d, e) char c, d, e; { return c + d + e; }
int F d1(long l) { g = (int)(l >> 16); return (int)l; }
long F d2(long l) { return l + 1; }
long F d3(long l) { g = 1; return l; }
int F d4(int a) { return 0; }
int F d5(int a, int b) { return b; }
void F d6(int a, int b) { }
int F d7(int a) { int *p = &a; return *p; }
int F d8(int a, int b, int c, int e, int h) { return a + b + c + e + h; }
int F d9(int a) { a++; return a; }
int F e1(int a, int b) { while (a) a--; return b; }
int F e2(char c) { return c; }
int F e3(int a, long l, int b) { return a + (int)l + b; }
int F e4(int *p) { return *p; }
int F e5(int _far *p, int a, int _far *q) { *q = a; return *p; }
int F e6(int a) { int v[4]; v[0] = 1; return v[a]; }
int F e7(int a, int b, int c) { f1(a); f1(b); return c; }
char F e8(char a, char b) { return a + b; }
int F e9(int a, int b) { return a * b; }
int F fa(int a, int b) { return a / b; }
int F fb(int a, int b, int c) { return a << b >> c; }
int F fc(int a, int b) { if (a > b) return a; return b; }
unsigned long F fd(unsigned a, unsigned b) { return (unsigned long)a * b; }
void F v0(void) { g = 1; }
int F v1(void) { return g; }
void F s1(int _far *p) { g = 1; }
int F s2(int _far *p) { return *p; }
int F s3(long a, long b) { return (int)b; }
int F ar(int a[], int n) { return a[n]; }
int F fp(int (*h)(int), int v) { return h(v); }
int F fq(int h(int), int v) { return h(v); }
struct S { int a, b; };
int F sp(struct S *s, int n) { return s->b + n; }
int F vo(volatile int a) { return a + a; }
int F rg(register int a, register int b) { while (b) { a += b; b--; } return a; }
long F lm(long a, int b) { return a + b; }
void F lm2(long a) { g = (int)a; }
char F cm(char a) { a++; return a; }
int F am(int a) { int *p = &a; *p += 2; return a; }
int F lo(int a, int b) { int x[3]; x[0] = a; x[1] = b; x[2] = g; return x[g]; }
int F b1(int a) { return a; }
int F b2(int a, int b, int c, int d) { return a - b + c - d; }
int F b3(long l, int a) { return (int)l + a; }
int F b4(int *p, char c) { return p[1] + c; }
int F b5(int a) { if ((char)a == (char)g) return 0; return 1; }
int F b7(char c, int *p) { *p = c; return 0; }
int F c1(int a, int b) { int r = f1(a); return f1(b) + r; }
int F c2(int a, int *p) { while (a--) f1(*p++); return a; }
int F c3(char a, char b, int c) { return a == b ? c : 0; }
int F c4(int a) { int v[4]; v[a] = a; return f1(v[1]); }
int F c7(int _far *p, int a) { return *p + a; }
int F c8(int a, int b) { if (a) f1(b); return a; }
