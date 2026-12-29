/* switches: /O1 /Gz; /O2 /Gz */
extern unsigned char t[], ub, uc; extern unsigned short us, w[]; extern char sc; extern int g, h; int __stdcall one(int); int __stdcall two(int, int);
int a1(int a) { return t[a]; }
int a2(int a) { one(t[a]); return 0; }
int a3(unsigned char *p) { return *p; }
int a4(unsigned char *p) { return p[1] + p[2]; }
int a5(void) { return ub + uc; }
int a6(void) { return us; }
int a7(int a) { return (unsigned char)a; }
int a8(int a) { return (unsigned char)(a + 1); }
int a9(int a) { return (unsigned short)(a * 3); }
int b1(int a) { return w[a]; }
int b2(unsigned char *p, int b) { return *p + b; }
int b3(unsigned char *p, int b) { return b - *p; }
int b4(int a) { g = ub; return a; }
int b5(unsigned char a) { return a; }
int b6(unsigned short a) { return a + 1; }
int b7(unsigned char *p) { return *p == 5; }
int b8(int a) { ub = (unsigned char)(ub + a); return 0; }
int b9(unsigned char *p) { int s = 0; while (*p) s += *p++; return s; }
int c1(int a, int b) { return (unsigned char)(a ^ b) + g; }
int c2(int a) { return one(a) & 0xff; }
int c3(int a) { return (unsigned char)one(a); }
int c4(unsigned char *p) { two(*p, p[1]); return 0; }
int c5(unsigned char *p, int i) { return p[i] << 8; }
int c6(unsigned char *p) { return (p[0] << 8) | p[1]; }
int c7(void) { return ub * 3; }
int c8(char *p) { return *p; }
int c9(short *p) { return *p + p[1]; }
int d1(int a, int b, int c) { g = a; h = b; return ub + c; }
