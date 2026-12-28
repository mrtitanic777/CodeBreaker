/* switches: /AM /G3s /GD /Oxs; /AM /G3s /Oxs; /AM /G2s /GD /Oxs */
extern int _far _pascal f1(long, int); extern int _far _cdecl f2(char _far *, long); extern long g; extern char _far *gp; extern long _near arr[4];
int a1(long x) { return f1(x, 3); }
int a2(char _far *p) { return f2(p, g); }
int a3(void) { return f2(gp, 0L); }
int a4(void) { return f2(gp, 5L) + f2(gp, 70000L); }
int a5(int i) { return f1(arr[i], i); }
int a6(char _far * _far *q) { return f2(*q, q[1] - q[0]); }
int a7(long x, long y) { return f1(x + y, 1); }
int _far _loadds a8(int x) { return f1(g, x); }
int _far _export _loadds _pascal a9(int x) { return f1(g, x); }
int _far _export _pascal b1(int x) { char b[8]; b[0] = (char)x; return f2(b, g); }
long b2(void) { return g; }
void b3(long x) { g = x; }
int b4(void) { long l; f2((char _far *)&l, 1L); return f1(l, 2); }
int b5(void) { struct { long a, b; } s; f2((char _far *)&s, 1L); return f1(s.b, 2); }
