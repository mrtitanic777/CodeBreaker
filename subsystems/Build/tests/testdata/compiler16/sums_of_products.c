/* switches: /AM /G2s /Ox ; /AM /G2s /Oxs ; /AM /G3s /Oxs */
struct six { int a, b, c; };
struct six s6[20]; char st[20][10]; int ar[30];
long g, h; int a, b, c; unsigned u; unsigned char ch; char sc; unsigned long ug; int _far *fp; int *np;
extern void f1(int); extern int f0(void); extern void f2(int,int);
int a1(int x) { return x * 6 + 12; }
int a2(int x) { return x * 10 + 5; }
int a3(int x) { return x * 4 + 4; }
int a4(int x) { return x * 100 + 100; }
int a5(int x) { return x * 6 - 6; }
int a6(int x) { return x * 2 + 2; }
int a7(int x, int y) { return x * 6 + y * 6; }
int a8(int x, int y) { return x * y + x * 3; }
int a9(int x) { return x * 5 + x; }
int b1(int x) { return x + x; }
int b2(int x) { return x * 7 - x; }
int b3(int x) { return x * -100; }
int b4(int x) { return x * -5; }
int b5(int x, int y) { return y - x * 5; }
int b6(int x, int y) { return y - x * 4; }
int b7(int x, int y) { return y + x * -5; }
int b8(int x) { return 100 - x * 5; }
int b9(int x, int y) { return y - x * a; }
int c1(int i) { return ar[(i + 1) * 3]; }
int c2(int i) { return s6[i * 2 + 1].b; }
char *c3(int i) { return st[i + 1]; }
char *c4(int i, char *p) { return p + (i + 1) * 6; }
int c5(int i) { return *(int *)((char *)ar + (i + 2) * 4); }
void c6(void) { *fp *= 10; }
void c7(void) { *np *= a; }
void c8(void) { *np++ *= 10; }
void c9(int i) { ar[i] *= i; }
void d1(void) { a *= f0(); }
void d2(void) { a *= b + 1; }
void d3(void) { a = b * a; }
void d4(void) { a = a * b * 3; }
void d5(void) { a = a * 3 + 1; }
void d6(void) { u *= 3; if (u) f1(a); }
void d7(void) { sc *= 3; }
void d8(void) { ch *= ch; }
void d9(void) { sc *= sc; }
void e1(void) { ch *= b; }
void e2(void) { int x = a; x *= 6; x += b; a = x; }
void e3(int x) { x *= 100; f2(x, x); }
void e4(void) { a *= 8; }
void e5(void) { a *= -1; }
void e6(void) { ch = ch * 10 + 1; }
int e7(int x) { return x * 6 / 3; }
int e8(int x) { return x * 100 / 100; }
unsigned e9(unsigned x) { return x * 10 / 10; }
int h1(int x) { return x * 10 % 10; }
int h2(int x) { return (x << 2) * 3; }
int h3(int x) { return x * 3 << 2; }
long h4(long x) { return x * 3 * 5; }
int h5(int x) { return (int)((long)x * 10 / 3); }
int h6(void) { return (int)(ug * 7) + 1; }
int h7(int x) { return (int)((long)x * 10); }
int h8(int x, int y) { return (int)((long)x * y); }
int h9(void) { return (int)(ug * 10 >> 3); }
