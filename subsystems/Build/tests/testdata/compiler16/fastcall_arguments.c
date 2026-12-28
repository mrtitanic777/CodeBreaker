/* switches: /AM /G2sw /Ox; /AM /G3s /Oxs; /AS /G2s /Ox */
/* Arguments of _fastcall calls that take work, and bytes where words are expected. */
#define F _near _fastcall
extern int F i2(int, int); extern int F i3(int, int, int); extern int F i5(int, int, int, int, int);
extern int F p3(int *, int, int); extern int F fl(long, int); extern int F fnp();
extern int F s3(char *, int *, char); extern int F sp(int *, char);
extern int g(int);
extern int np(); extern int va(int, ...);
int x, y, z, *p, *q; char c, d; unsigned char uc; signed char sc; long l, m; int _far *f; char buf[4]; int arr[4];
int (*pf)(); int (_near _fastcall *pfc)(char, int); int (_near _fastcall *pfi)(int, int, int, int);
int a1(void) { return i3(x+1, y, z); }
int a2(void) { return i3(x, y+1, z); }
int a3(void) { return i3(*p, *q, z); }
int a4(void) { return i3(x*y, y, z); }
int a5(void) { return i3(g(1), y, z); }
int a6(void) { return i3(x, g(1), z); }
int a7(void) { return i3(g(1), g(2), g(3)); }
int a8(void) { return i5(x+1, y, z, x+2, y+3); }
int a9(void) { return i5(x, y, z, g(1), g(2)); }
int b1(void) { return i3(x+1, g(2), y+z); }
int b2(int a, int b) { return i3(a, b, a+b); }
int b3(int a, int b) { return i3(b, a, 0); }
int b4(void) { return i2(i2(1, 2), i2(3, 4)); }
int b5(void) { return fl(l*m, x+1); }
int b6(void) { return fl(*f + 1L, *p); }
int b7(int a, long b) { return fl(b, a); }
int b9(void) { return fnp(c, uc, sc); }
int c1(void) { return np(c, uc, sc); }
int c2(void) { return va(1, c, uc); }
int c3(void) { return pf(c) + pfc(c, c); }
int c4(void) { return pfi(x, y, z, x); }
int c5(void) { return s3(buf, arr, c); }
int c6(void) { int w[3]; w[0] = x; return p3(w, w[0], y) + sp(&w[1], 0); }
int c7(int (_near _fastcall *h)(int, int, int, int), int a) { return h(a, a+1, a+2, a+3); }
int c8(void) { return i3(x/y, y/x, z) + i3(x<<y, y>>z, z); }
int c9(void) { return i3(x == 1, y ? 2 : 3, z && x); }
