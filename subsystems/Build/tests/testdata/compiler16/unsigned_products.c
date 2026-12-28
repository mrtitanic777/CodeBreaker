/* switches: /AM /G2s /Ox; /AM /G2s /Oxs */
extern int g, h(int); extern unsigned u, v; extern long l; extern unsigned long m; extern unsigned char b;
unsigned m1(unsigned a, unsigned c) { return a * c; }
unsigned m2(unsigned a, int c) { return a * c; }
int m3(int a, int c) { return a * c; }
void m4(void) { u = u * v; }
void m5(void) { u *= v; }
unsigned m6(unsigned a) { return a * 7; }
unsigned m7(unsigned a) { return a * 100; }
unsigned m8(unsigned a, unsigned c) { return a * c + a; }
unsigned m9(unsigned char a, unsigned char c) { return a * c; }
unsigned m10(unsigned a) { return a * b; }
void m11(void) { u *= 100; }
unsigned m12(unsigned a) { return a * a; }
unsigned m13(unsigned *p, unsigned a) { return p[1] * a; }
void s1(void) { l <<= 3; }
void s2(void) { l >>= 5; }
void s3(void) { m >>= 9; }
long s4(long a) { return a << 4; }
unsigned long s5(unsigned long a) { return a >> 7; }
void s6(void) { l <<= 1; }
void s7(void) { l <<= 2; }
long s8(long a, int n) { return a << n; }
int s9(long a) { return (int)(a >> 4); }
