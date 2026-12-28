/* switches: /AM /G2sw /Ox */
extern int h(void); extern unsigned char uc(void); extern char sc(void); extern long lg(int); extern int g; extern char c; extern char _far *fp(int);
int a1(void) { return h() & 0xff; }
unsigned a2(void) { return uc(); }
int a3(void) { return sc(); }
void a4(void) { g = h() & 0xff; }
void a5(void) { c = (char)h(); }
void a6(void) { g = (char)h(); }
void a7(void) { if (uc()) g = 1; }
void a8(void) { if ((char)h() == 3) g = 1; }
int a9(void) { return (unsigned char)h() + 1; }
int b1(void) { return h() & 0x7f; }
int b2(void) { return h() & 0xff00; }
int b3(void) { return (h() >> 8) & 0xff; }
int b4(int a) { return a & 0xff; }
long b5(int x) { long r = lg(1); if (r == 0) r = lg(2); return r; }
long b6(void) { long a[2]; long r = lg(1); if (r != 0) r = a[1]; return r; }
int b7(void) { char _far *p = fp(1); if (p) return *p; return 0; }
void b8(void) { if (lg(3)) g = 1; }
void b9(void) { if (lg(3) == 0) g = 1; }
int c1(long l) { if (l) return 1; return 2; }
int c2(void) { long r = lg(1); if (r < 0) return 1; return (int)r; }
int c3(void) { char _far *p; if ((p = fp(1)) == 0) return 3; h(); return *p; }
