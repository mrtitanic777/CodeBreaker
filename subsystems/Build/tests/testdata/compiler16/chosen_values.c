/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int, int); extern int g, h, k;
int a1(int a) { int v; if (a) v = 5; else v = 6; return e1(v); }
int a2(int a) { int v; if (a) v = g; else v = h; return e1(v); }
int a3(void) { int v; if (g) v = 5; else v = h; return e1(v); }
int a4(int a) { int v; if (a) v = g; else v = h; if (k) k = 1; return e1(v); }
int a5(void) { int v; if (g) v = 5; else if (h) v = 7; else v = 9; return e1(v); }
int a6(int a, int b) { int v; if (a) v = g; else if (b) v = h; else v = 9; return e1(v); }
int a7(int a, int b) { int v; if (a) { v = g; if (b) v = h; } else v = 9; return e1(v); }
int a8(int a, int b) { int v; v = 1; if (a) v = g; if (b) v = h; return e1(v); }
int a9(int a) { int v; if (a) { v = g; h = 1; } else { v = h; g = 1; } return e1(v); }
int b1(int a) { int v; if (a == 5) v = g; else v = a; return e1(v); }
int b2(int a) { int v; if (a) v = a; else v = h; return e1(v); }
int b3(int a) { int v; if (a > 7) v = g; else v = h; return e1(v); }
int b4(int a) { int v; if (a) v = g; else v = h; k = v; return 0; }
int b5(int a) { int v; if (a) v = g; else v = h; return e2(v, v); }
int b6(int a) { int v; if (a) v = g; else v = h; return e2(a, v); }
int b7(int a) { int v; if (a) v = g; else v = h; return e2(v, a); }
int b8(int a) { int v; if (a) v = g; else v = h; return e2(v, k); }
int b9(int a, int *p) { int v; if (a) v = g; else v = h; return e2(v, *p); }
int c1(int a) { int v, w; if (a) { v = g; w = h; } else { v = h; w = g; } return e2(w, v); }
int c2(int a) { int v, w, x; if (a) { v = g; w = 3; x = 5; } else { v = h; w = 4; x = 6; } return e2(v, w) + x; }
int c3(int a) { int v, w; if (a) { w = 3; v = g; } else { w = 4; v = h; } return e2(v, w); }
int c4(int a) { int v; if (a) v = g; else return 0; return e1(v); }
int c5(int a) { int v; switch (a) { case 1: v = 5; break; case 2: v = 7; break; default: v = 1; } return e1(v); }
int c6(int a) { int v; v = g; if (a) v = h; return e1(v); }
int c7(int a) { int v; v = g; if (a) v++; return e1(v); }
int c8(int a) { int v; if (a) v = g; else v = h; if (v) return e1(v); return 0; }
int c9(int a) { int v; if (a) v = g; else v = h; k = v; return e1(v); }
int d1(int a) { int v; if (a) goto x; v = g; goto y; x: v = h; y: return e1(v); }
int d2(int a) { int v; if (a) { v = g; k = 5; } else { v = h; } return e1(v); }
int d3(int a) { int v; if (a) h = 5; if (a) v = g; else v = h; return e1(v); }
