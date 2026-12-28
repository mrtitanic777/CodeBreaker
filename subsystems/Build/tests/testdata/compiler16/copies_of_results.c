/* switches: /AM /G2s /Oxs */
extern int g, h; extern int e0(void); extern int e1(int); extern int e2(int,int); extern int _pascal p1(int); extern int _far _pascal ef(char _far *); extern char d[];
int a1(int a) { int v; while (v = e1(a), v != 0) a = v; return a; }
int a2(int a) { int v; v = e1(a); if (v) a = v; return e1(a) + a; }
int a3(int a) { int v; v = e1(a); if (v) { a = v; e1(3); } return e1(a) + v; }
int a4(int a) { int v = e1(a); if (v) g = v; return e1(v); }
int a5(int a) { int v = e1(a); if (v == 0) return 0; g = v; return e1(v); }
int a6(int a) { int v = e1(a); if (v == 0) return 0; g = v + 1; return e1(v); }
int a7(int a) { int v = e1(a); if (v == 0) return 0; a = v; e1(v + 1); return e2(v, a); }
int a8(int a) { int v = e1(a); if (v == 0) return 0; if (v == g) return 5; return e1(v) + v; }
int a9(int a) { int v = e1(a); if (v == 0) return 0; g = v & 5; return e1(v); }
int b1(int a) { int v = e1(a); if (v == 0) return 0; g = d[v]; return e1(v); }
int b2(int a) { int v; while ((v = e1(a)) != 5) a = v; return a; }
int b3(int a) { int v; do { v = e1(a); if (v) a = v; } while (v); return a; }
int b4(int a) { long v; int n = e1(a); if (n == 0) return 0; v = n; return e2((int)v, (int)(v >> 16)) + n; }
int c1(int a) { int v = e1(a); int r = 0; if (v) { r = p1(g); r = ef((char _far *)(((unsigned long)(unsigned)h << 16) | (unsigned)r)); } return r; }
int c2(int a) { int v = e1(a); int r = 0; if (v) { r = p1(g); r = ef((char _far *)(((unsigned long)(unsigned)0 << 16) | (unsigned)r)); } return r; }
int c3(int a) { int r; int v = e1(a); r = 0; if (v != 0) { r = p1(g); r = ef((char _far *)(((unsigned long)(unsigned)0 << 16) | (unsigned)r)); } return r; }
int c4(int a) { int r; int s; int v = e1(a); r = 0; if (v != 0) { r = ef(d); r = ef((char _far *)(((unsigned long)(unsigned)0 << 16) | (unsigned)r)); } return r; }
long c5(int a2, int a1) { long v; if (a2 != 0 || a1 != 0) { v = a1; v = e1(a2); e1((int)v); e1((int)v); } return 0; }
int d1(int a) { int r; int s; int v; s = 0; v = e1(a); r = 0; if (v != 0) { r = p1(g); r = ef((char _far *)(((unsigned long)(unsigned)s << 16) | (unsigned)r)); } return r; }
int d2(int a) { int r; int v; int s = 0; v = e1(a); r = 0; if (v != 0) { r = ef("abc"); r = ef((char _far *)(((unsigned long)(unsigned)s << 16) | (unsigned)r)); } return r; }
int d3(int a) { int r; int s = 0; r = e1(a); return ef((char _far *)(((unsigned long)(unsigned)s << 16) | (unsigned)r)); }
int d4(int a) { int r; int s = 0; r = 5; if (a) r = e1(a); return ef((char _far *)(((unsigned long)(unsigned)s << 16) | (unsigned)r)); }
