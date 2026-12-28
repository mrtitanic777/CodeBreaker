/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int g, h; extern unsigned char gc; extern unsigned gu; extern unsigned char *gp;
int a1(int a) { g = a & 0xff; return 0; }
int a2(int a) { gu = (unsigned char)a; return 0; }
int a3(int a) { return a & 0xff; }
int a4(int a) { return e1(a & 0xff); }
int a5(void) { return g & 0xff; }
int a6(void) { h = g & 0xff; return 0; }
int a7(void) { h = gc; return 0; }
int a8(unsigned char a) { h = a; return 0; }
int a9(int a) { h = (a & 0xff) + 1; return 0; }
int b1(int *p) { h = *p & 0xff; return 0; }
int b2(void) { h = *gp; return 0; }
int b3(int a) { gu = a & 0xff; h = a; return 0; }
int b4(int a) { int v = e1(a); h = v & 0xff; return v; }
int b5(int a) { h = (a >> 8) & 0xff; return 0; }
int c1(long a) { while (1) { if (g == 0) return 0; if (e1((int)a) == 0) break; *(int *)&a += 1; } return (int)a; }
long c2(int a, int b, int c) { while (1) { if (*(*(char far **)&a) == 0) return 0; if (e1(*(*(char far **)&a)) == 0) break; *(unsigned long *)&a = ((unsigned long)(unsigned)b << 16) | (unsigned)(a + 1); } return *(long *)&a; }
int c3(int a, int b) { *(unsigned long *)&g = ((unsigned long)(unsigned)b << 16) | (unsigned)(a + 1); return e1(b); }
int c4(int a, int b) { *(unsigned long *)&g = ((unsigned long)(unsigned)b << 16) | (unsigned)(a + 1); e1(b); return e1(b); }
int c5(int a, int b) { int v = e1(a); int w = e1(b); *(unsigned long *)&g = ((unsigned long)(unsigned)w << 16) | (unsigned)(v + 1); e1(v); return e1(w); }
int c6(int a, int b) { int v = e1(a); int w = e1(b); *(unsigned long *)&g = ((unsigned long)(unsigned)w << 16) | (unsigned)v; e1(v); return e1(w); }
int c7(int a, int b) { int v = e1(a); int w = e1(b); *(unsigned long *)&g = ((unsigned long)(unsigned)w << 16) | (unsigned)h; e1(v); return e1(w); }
int c8(int a, int b) { int v = e1(a); int w = e1(b); *(unsigned long *)&g = ((unsigned long)(unsigned)w << 16) | 5; e1(v); return e1(w); }
