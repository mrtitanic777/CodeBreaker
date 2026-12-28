/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int, int); extern int el(int, long); extern int ef(char far *); extern unsigned long l0(void); extern int g, h; extern unsigned long gl;
#define MK(s,o) ((char far *)(((unsigned long)(unsigned)(s) << 16) | (unsigned)(o)))
int a1(int a) { return el(5, (unsigned)a); }
int a2(int a) { return el(5, (unsigned)g); }
int a3(int a) { return el(5, (long)a); }
int a4(int a) { return el((unsigned)a, 5); }
int a5(int a) { int d = 0; int v; v = e0(); return ef(MK(d, v)); }
int a6(int a) { int v; v = e1(a); return ef(MK(0, v)); }
int a7(int a) { return ef(MK(0, a)); }
int a8(int a) { return ef(MK(a, 0)); }
int a9(int a) { return ef(MK(a, 5)); }
int aa(int a) { return el(5, (unsigned)(a + 1)); }
int ab(int a, int b) { return ef(MK(a, b)); }
int ac(int a) { return ef(MK(a, g)); }
int b1(int a) { int v, w; v = e1(a); w = 0; if (v != 0) { w = e1(5); } return w; }
int b2(int a) { int v, w; v = e1(a); w = 0; if (v != 0) { w = e1(5); w = e1(w); } return w; }
int b3(int a) { int v, w; v = e1(a); w = 3; if (v != 0) { w = e1(5); w = e1(w); } return w; }
int b4(int a) { int v, w; v = e1(a); h = 0; if (v != 0) return 5; return 6; }
int b5(int a) { int v, w; v = e1(a); w = g; if (v != 0) { w = e1(5); w = e1(w); } return w; }
int c1(int a) { int v; v = g; if (v != 0x20 && v == 0) { v = e1(3); e1(4); g = 5; e1(v); v = g; } return v; }
int c2(int a) { int v; v = e0(); e0(); h = v; v = g; if (h) h = 5; h = v; return 0; }
int c3(int a) { int v; v = g; h = v; if (v) v = 3; e1(v); v = e0(); e0(); return v; }
int c4(int a) { int v; v = g; if (v == 5) h = v; v = e0(); e0(); return v; }
int c5(int a) { int v; v = g; if (v == 5) h = v; v = h; if (v == 5) g = v; return 0; }
int d1(char far *p) { while (1) { if (*p == 0) return 0; if (e1(*p) == 0) break; p++; } return 5; }
int d2(int a) { while (1) { if (g == 0) return 0; if (e1(a) == 0) break; h++; } return 5; }
int d3(int a) { while (1) { if (g == 0) break; if (e1(a) == 0) break; h++; } return 5; }
int d4(int a) { while (1) { if (g == 0) return 0; h++; } }
int d5(int a) { while (1) { if (g == 0) return h; if (e1(a) == 0) return 3; h++; } }
int d6(int a) { while (g) { if (e1(a) == 0) return 3; h++; } return 0; }
int d7(int a) { while (1) { e0(); if (g == 0) return 0; h++; } }
int d8(int a) { while (1) { if (g == 0) { e0(); return 0; } if (e1(a) == 0) break; h++; } return 5; }
int e3(int a) { unsigned long v; v = l0(); if (gl <= v) return (int)v; return 0; }
int e4(int a) { unsigned long v; v = l0(); if (v >= gl) return (int)v; return 0; }
int e5(int a) { unsigned long v; v = l0(); if (v < gl) return (int)v; return 0; }
int e6(int a) { unsigned long v; v = l0(); if (gl == v) return (int)v; return 0; }
int e7(unsigned long a) { if (gl <= a) return 1; return 0; }
int e8(unsigned long a) { if (a <= gl) return 1; return 0; }
