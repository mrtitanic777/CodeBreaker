/* switches: /AM /G2sw /Ox */
extern long lg(int); extern int h(void); extern int g; extern char _far *fp(int); extern void t2(char _far *, long);
long a1(void) { long r = lg(1); h(); return r; }
long a2(int x) { long r = lg(1); if (x) r = lg(2); h(); return r; }
long a3(int x) { long r = 0; if (x) r = lg(2); return r; }
int a4(void) { char _far *p = fp(1); h(); return *p; }
int a5(void) { char _far *p = fp(1); h(); return p[0] + p[1]; }
void a6(void) { char _far *p = fp(1); long l = lg(2); t2(p, l); t2(p, l); }
long a7(void) { long r = lg(1), s = lg(2); return r + s; }
void a8(long l) { while (l) l = lg((int)l); }
void a9(char _far *p) { while (*p) p = fp(*p); }
int b1(char _far *p) { int n = 0; while (*p) { ++p; ++n; } return n; }
int b2(int x) { char _far *p; if (x) p = fp(1); else p = fp(2); return *p; }
long b3(void) { long a = lg(1), b = lg(2), c = lg(3); h(); return a + b + c; }
void b4(int i, int j) { char _far *p = fp(1); g = i + j; g += i * j; h(); t2(p, i + j); }
