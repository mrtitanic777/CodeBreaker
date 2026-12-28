/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int, int); extern long l0(void); extern int g, h; extern long gl, gm;
int b1(int a) { long v; int u; v = l0(); if (a == 0) u = (int)v & 0xffef; else u = (int)v | 0x10; return e2(u, (int)(v >> 16)); }
int d1(int a) { long v; v = l0(); return (int)(v >> 8); }
int d2(int a) { long v; v = l0(); return (int)(v >> 16); }
int d3(int a) { long v; v = l0(); return (int)(v >> 16) + (int)v; }
int d4(int a) { long v; v = gl; return e2((int)v, (int)(v >> 16)); }
int d5(int a) { long v; v = l0(); if (v) return 1; return 0; }
long d6(int a) { long v; v = l0(); if (v) return v; return 7; }
long d7(int a) { long v; v = l0(); gl = v; return v; }
long d8(int a) { long v; v = l0(); gl = v; gm = v; return 0; }
long d9(long a) { long v; v = a + 1; gl = v; return v; }
int da(int a) { int v; int u; v = e0(); if (a == 0) u = v & 0xffef; else u = v | 0x10; return e1(u); }
int db(int a) { int u; if (a == 0) u = g & 0xffef; else u = g | 0x10; return e1(u); }
int dc(int a) { int u; if (a == 0) u = g + 5; else u = g - 0x1000; return e1(u); }
int dd(int a) { int u; if (a == 0) u = g; else u = 5; return e1(u); }
int de(int a) { int u; if (a == 0) u = g & 0xffef; else u = g | 0x10; return e2(3, u); }
int df(int a) { int u; if (a == 0) u = g & 0xffef; else u = g | 0x10; h = u; return 0; }
int dg(int a) { int u; if (a == 0) u = e0() & 0xffef; else u = 5; return e1(u); }
long dh(int a) { char far *p; p = (char far *)l0(); if (*p) return 0; return (long)p; }
long di(int a) { long v; long w; v = l0(); w = l0(); return v + w; }
int f1(int a) { int v; v = g; if (a) h = 1; return e1(v); }
int f2(int a) { int v; v = g + 1; if (a) h = 1; return e1(v); }
int f3(int a) { int v; if (a == 0) v = g; else if (a == 1) v = h; else v = 9; return e1(v); }
int f4(int a) { int v; if (a) v = g; else v = h; return e1(v + 1); }
int f5(int a) { int v; if (a) v = g; else v = h; e0(); return v; }
int f6(int a) { int v; if (a) v = g; else v = h; return v; }
int f7(int a, int b) { int v, w; if (a) { v = g; w = 3; } else { v = h; w = 4; } return e2(v, w); }
int f8(int a) { int v; v = 1; if (a) v = 2; return e1(v); }
int f9(int a) { int v; v = 1; if (a) v = 2; e1(v); return 0; }
int fa(int a) { char v; if (a) v = 1; else v = (char)g; return e1(v); }
int g1(int a) { int d = 0; if (a == 5) h = d; return e1(a); }
int g2(int a) { int d = 7; h = d; return e1(a); }
int g3(int a) { int d = 7; if (g) h = d + 1; return e1(a); }
int g4(int a) { long d = 7; if (g) gl = d; return e1(a); }
int g5(int a) { int d = 7, f = 8; if (g) h = d; if (h) g = f; return e1(a); }
int g6(int a) { int d = 7; if (g) a = 1; e1(a); return d; }
int g7(int a) { long v; v = l0(); if (a) h = 1; return e2((int)v, (int)(v >> 16)); }
int g8(int a) { long v; v = l0(); if (a) h = 1; gl = v; return 0; }
