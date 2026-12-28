/* switches: /AM /G2s /Oxs */
extern int g, h, k, m; extern int _far _pascal P0(void); extern unsigned char bg, bh; extern long lg, lh; int near q1, q2; static int s1, s2; extern int ga[8];
int _near a1(void) { return g + h; }
int _near a2(void) { return h + g; }
int _near a3(void) { return g + m + h; }
int _near a4(void) { return m + h + g; }
int _near a5(int a, int b, int c) { return a + b + c; }
int _near a6(int a, int b, int c) { return c + b + a; }
int _near a7(int a, int b, int c) { return b + c + a; }
int _near a8(int a, int b, int c) { return c + a + b; }
int _near a9(int a, int b, int c) { return a + (b + c); }
int _near b1(int a, int b, int c) { return c + (b + a); }
int _near b2(int a) { return a + g; }
int _near b3(int a) { return g + a; }
int _near b4(void) { if (g > h) return 1; return 0; }
int _near b5(void) { if (h > g) return 1; return 0; }
int _near b6(void) { return q1 + q2; }
int _near b7(void) { return q2 + q1; }
int _near b8(void) { return s2 + g; }
int _near b9(void) { return g + s2; }
int _near c1(void) { return q1 + g; }
int _near c2(void) { return g + q1; }
long _near c3(long a, long b) { return a + b; }
long _near c4(long a, long b) { return b + a; }
long _near c5(void) { return lg + lh; }
long _near c6(void) { return lh + lg; }
int _near c7(long a, long b) { if (a > b) return 1; return 0; }
int _near c8(long a, long b) { if (b > a) return 1; return 0; }
int _near c9(int a, int b) { return b & a; }
int _near d1(int a, int b) { return b | a; }
int _near d2(int a, int b) { return b ^ a; }
int _near d3(unsigned char a, unsigned char b) { return b + a; }
int _near d4(unsigned char a, unsigned char b) { if (b > a) return 1; return 0; }
int _near d5(unsigned char a, unsigned char b) { if (a > b) return 1; return 0; }
int _near d6(void) { if (bh == bg) return 1; return 0; }
int _near d7(int a, int b) { if (b > a) return 1; return 0; }
int _near d8(int a, int b) { if (a > b) return 1; return 0; }
int _near d9(int a, int b) { return b == a; }
int _near e1(int *p, int a) { return *p + a; }
int _near e2(int *p, int a) { return a + *p; }
int _near e3(int *p, int *q) { return *p + *q; }
int _near e4(int *p, int *q) { return *q + *p; }
int _near e5(int a) { return ga[1] + g; }
int _near e6(int a) { return g + ga[1]; }
int _near e7(int a) { return ga[1] + ga[2]; }
int _near e8(int a) { return ga[2] + ga[1]; }
int _near e9(int a) { return ga[a] + g; }
int _near f1(int a) { return g + ga[a]; }
int _near f2(int a, unsigned char b) { return a + b; }
int _near f3(int a, unsigned char b) { return b + a; }
int _near f4(unsigned char a, int b) { return a + b; }
int _near f5(unsigned char a, int b) { return b + a; }
int _near f6(int a, int b) { return (b + a) * 3; }
void _near f7(int a, int b) { g = b * a; }
void _near f8(int a, int b) { g = h * k + b * a; }
int _near f9(int a, int b, int c) { return c - (b + a); }
