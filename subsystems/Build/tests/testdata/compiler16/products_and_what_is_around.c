/* switches: /AM /G2s /Ox ; /AM /G3s /Ox ; /AM /G2sw /Ox ; /AS /G2s /Ox */
struct six { int a, b, c; };
struct ten { int a, b, c, d, e; };
struct six s6[20];
struct ten s10[20];
extern struct six _far f6[20];
long g, h; int a, b, c; unsigned u; unsigned char ch; char sc; unsigned long ug;
extern int f0(void); extern void f1(int); extern long fl(void); extern void f2(int, int); extern void fll(long);
void a1(void) { a = b * 3; }
void a2(void) { a = b * 3 + c; }
void a3(void) { a = c + b * 10; }
void a4(void) { a *= 10; }
void a5(void) { u = u * 5; }
void a6(void) { a = b * 10 + ch - '0'; }
int a7(char *s) { int n = 0; while (*s >= '0') n = n * 10 + *s++ - '0'; return n; }
int a8(int x, int y) { return x * 3 + y * 5; }
int a9(int x) { return x * 10 + x; }
void b1(void) { f1(b * 6); }
void b2(int x) { f1(x * 6); f1(x); }
void b3(void) { f1(f0() * 10); }
int b4(int i) { return s6[i].b; }
int b5(int i) { return s10[i].c; }
void b6(int i, int v) { s10[i].c = v; }
int b7(struct ten *p, int i) { return p[i].b; }
int b8(int i) { return f6[i].b; }
int b9(struct six _far *p, int i) { return p[i].b; }
int c1(unsigned char x) { return x * 10; }
int c2(char x) { return x * 5; }
void c3(void) { ch = ch * 5; }
void c4(void) { ch *= 3; }
int c5(int x) { return (x + 1) * 6; }
int c6(int x, int y) { return (x - y) * 12; }
int c7(int *p) { return *p * 7; }
int c8(int x) { if (x * 3 > 100) return 1; return 0; }
int c9(int x) { return x * 3 / 7; }
void d1(void) { g = h * 3; }
void d2(void) { g *= 10; }
void d3(void) { g = h * 5 + g; }
void d4(void) { g = g + h * 5; }
void d5(void) { g = (long)a * 10; }
void d6(void) { g = fl() * 10; }
void d7(void) { fll(g * 10); }
void d8(void) { ug = ug * 10 + ch; }
void d9(void) { ug *= 10; ug += a; }
int e1(void) { return (int)(g * 10); }
void e2(long *p) { *p *= 10; }
void e3(long _far *p) { *p = *p * 10; }
void e4(void) { if (g * 3 > h) a = 1; }
void e5(void) { g = u * 10L; }
void e6(void) { g = -(g * 3); }
void e7(void) { g = h * 10 / 3; }
void e8(int x, int y, int z) { f2(x * 3, y * 5); f2(z, x); }
int e9(int n) { int i, t = 0; for (i = 0; i < n; i++) t += i * 7; return t; }
void h1(int i) { s6[i].a = s6[i].b; }
void h2(int i, int j) { s6[i].a = s6[j].b; }
void h3(int i) { s10[i + 1].a = 5; }
struct ten *h4(int i) { return &s10[i]; }
struct ten *h5(int i) { return s10 + i; }
int h6(int x) { return x * -5; }
int h7(int x, int y) { return y - x * 5; }
int h8(int x) { return x * 5 & 0xFF; }
