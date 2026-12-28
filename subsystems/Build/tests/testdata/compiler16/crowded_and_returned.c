/* switches: /AM /G2s /Oxs */
extern int g, h, k; extern int e0(void); extern int e1(int); extern int e2(int,int);
int d1(int a, int b, int c) { e1(a); if (b == c) return 0; return e1(a); }
int d2(int a, int b, int c) { e1(a); if (b == c) return 0; e1(a); if (h) return 0; return e1(a); }
int d3(int a, int b, int c) { e1(a); if (b == c) g = 5; e1(a); if (h) g = 6; return e1(a); }
int d4(int a, int b, int c) { e1(a); if (b == c) g = 5; e1(a); if (h) g = 6; e1(a); if (k) g = 7; return e1(a); }
int d5(int a, int b, int c) { e1(a); if (b == c) g = 5; e1(a); return e1(a); }
int d6(int a, int b, int c) { e1(a); e1(a); if (b == c) g = 5; return e1(a); }
int d7(int a, int b, int c) { e1(a); e1(a); e1(a); if (b == c) g = 5; return e1(a); }
int d8(int a, int b, int c) { e1(a); if (b) g = 5; e1(c); return e1(a); }
int d9(int a, int b, int c) { e1(a); if (b == c) return 0; g = 5; return e1(a); }
int e3(int a, int b, int c, int d) { e2(a, d); if (b == c) return 0; return e2(a, d); }
int e4(int a, int b, int c) { if (b == c) return 0; e1(a); return e1(a); }
int e5(int a, int b, int c) { if (b == c) g = 5; e1(a); if (h) g = 6; return e1(a); }
int e6(int a, int b, int c) { if (b == c) g = 5; e1(a); if (h) return 0; return e1(a); }
int e7(int a, int b) { int v = e0(); int w = e0(); e1(a); if (h) g = 5; return e2(v, w); }
int e8(int a, int b) { int v = e0(); int w = e0(); if (a) g = 5; return e2(v, w); }
int e9(int a, int b) { int v = e0(); int w = e0(); if (a) return 5; return e2(v, w); }
int f1(int a, int b) { int v = e0(); int w = e0(); if (h) return 5; return e2(v, w); }
int f2(int a, int b) { int v = e0(); if (a) g = 5; if (b) g = 6; return e1(v); }
int f3(int a, int b) { int v = e0(); g = a; h = b; if (k) g = 6; e1(6); return e1(v); }
int f4(int a, int b) { int v = e0(); if (a) g = 6; e1(b); return e1(v); }
int f5(int a, int b) { int v = e0(); e1(a); e1(b); return e1(v); }
int f6(int a, int b) { int v = e0(); e1(a); if (h) g = 6; e1(b); return e1(v); }
