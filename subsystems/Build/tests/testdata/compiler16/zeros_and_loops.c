/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int,int); extern int ef(char far *); extern int g, h, k; extern int far *gf;
#define MK(s,o) ((char far *)(((unsigned long)(unsigned)(s) << 16) | (unsigned)(o)))
int a1(int a, int b) { int v = e0(); if (v == 0) { if (a == 0 && b == 0) return 0; e1(b); } return e1(v); }
int a2(int a, int b) { int v = e0(); if (v == 0) { if (a == 0) return 0; e1(b); } return e1(v); }
int a3(int a, int b) { int v = e0(); if (v == 0) { g = 0; e1(b); } return e1(v); }
int a4(int a, int b) { int v = e0(); if (v == 0) { if (g == 0) return 0; e1(b); } return e1(v); }
int a5(int a, int b) { int v = e0(); if (v == 0) { e2(0, b); } return e1(v); }
long a6(int a, int b) { int v = e0(); if (v == 0) { if (a == 0 && b == 0) return 0; e1(b); } return e1(v); }
long a7(int a, int b) { int v = e0(); if (v == 0) { if (a == 0 && b == 0) return 0; e2(b, 8); } return e1(v); }
int a8(int a, int b) { int v = e0(); if (v == 0) { if (a == 0 && b == 0) return 5; e1(b); } return e1(v); }
int a9(int a, int b) { int v = e2(5, a); if (v == 0) { if (a == 0 && b == 0) return 0; e1(b); } return e1(v); }
int b1(int a, char far *p) { g = a; while (1) { if (*p == 0) return 0; if (e1(*p) == 0) break; p++; } return 5; }
int b2(int a, int b) { g = a; while (1) { if (h == 0) return 0; if (e1(b) == 0) break; h++; } return 5; }
int b3(int a, int b) { g = a; while (h) { if (e1(b) == 0) break; h++; } return 5; }
int b4(int a, int b) { g = a; do { if (e1(b) == 0) break; h++; } while (h); return 5; }
int b5(int a, int b) { g = 5; while (1) { if (h == 0) return 0; if (e1(b) == 0) break; h++; } return 5; }
int b6(int a, int b) { g = a; h = 6; while (1) { if (h == 0) return 0; if (e1(b) == 0) break; h++; } return 5; }
int b7(int a, int b) { e0(); while (1) { if (h == 0) return 0; if (e1(b) == 0) break; h++; } return 5; }
long c1(int a, int b, int c) { g = a; while (1) { if (*(*(char far **)&b) == 0) return 0; if (e1(*(*(char far **)&b)) == 0) break; *(unsigned long *)&b = ((unsigned long)(unsigned)c << 16) | (unsigned)(b + 1); } return *(long *)&b; }
int d1(int a) { int v = e1(a); int w = 0; if (v) { w = e1(5); w = ef(MK(0, w)); } return w; }
int d2(int a) { int v = e1(a); int w = 0; if (v) { w = e1(5); w = ef(MK(h, w)); } return w; }
int d3(int a) { int w = 0; if (a) { w = e1(5); w = ef(MK(0, w)); } return w; }
int d4(int a) { int w = 0; if (a) { w = ef(MK(0, e0())); } return w; }
int d5(int a) { int w = 0; if (a) { w = e1(5); w = el(MK(0, w), 3); } return w; }
int d6(int a) { int w = 0; if (a) { w = e1(5); w = ef((char far *)(unsigned long)(unsigned)w); } return w; }
int d7(void) { return ef(MK(0, e0())); }
int d8(void) { return ef((char far *)(unsigned long)(unsigned)e0()); }
int d9(void) { int w = e0(); return ef(MK(0, w)); }
