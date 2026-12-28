/* switches: /AM /G2s /Oxs; /AM /G0 /Ox */
extern int g; extern char c; extern unsigned char uc; extern int e1(int);
int a1(int a) { return a << 8; }
int a2(void) { return g << 8; }
int a3(int a) { return e1(a) << 8; }
int a4(int a) { return a * 256; }
int a5(int a) { c >>= 2; return 0; }
int a6(int a) { uc >>= 4; return 0; }
int a7(int a) { uc >>= 1; return 0; }
int a8(int a) { c >>= 1; return 0; }
int a9(char *p) { *p >>= 3; return 0; }
int b1(char *p) { *p <<= 3; return 0; }
int b2(int *p) { *p >>= 3; return 0; }
int b3(int a) { g <<= 8; return 0; }
int b4(int a) { a <<= 3; return e1(a) + a; }
int b5(int a) { return a * -5; }
int b6(int a, int b) { return a * b * 3; }
int b7(int a) { return e1(a) * 100; }
int b8(int a) { return e1(a) * 3; }
int b9(int a) { return (a >> 8) + (a << 8); }
int c2(int a) { uc >>= a; return 0; }
int c3(int a) { c >>= a; return 0; }
int c4(int a) { return c >>= 2; }
int c5(int a) { char v = a; v >>= 2; return v; }
int c6(int a) { c = c >> 2; return 0; }
int c7(int *p) { return *p << 8; }
int c8(int *p, int i) { return p[i] * 256; }
int c9(int a) { g = a << 8; return e1(a); }
int d1(int a) { return (a << 8) | 5; }
int d2(int a, int b) { return (a << 8) | b; }
int d3(int a, char b) { return (a << 8) | b; }
int d4(unsigned char a, unsigned char b) { return (a << 8) | b; }
int d5(int a, int b) { return e1((a << 8) + b); }
