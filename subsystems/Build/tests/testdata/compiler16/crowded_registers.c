/* switches: /AM /G2s /Oxs */
extern int g, h, k; extern int e0(void); extern int e1(int); extern int e2(int,int);
int a1(int a, int b, int c) { e1(a); if (b == c) g = 5; return e1(a); }
int a2(int a, int b, int c) { e1(a); if (b == 0) g = c; return e1(a); }
int a3(int a, int b, int c) { e1(a); if (b == 0) g = 5; h = c; return e1(a); }
int a4(int a, int b) { int v = e1(a); g = b; if (h == 0) g = 5; return e2(v, a); }
int a5(int a, int b) { int v = e1(a); if (h == 0) g = b; return e2(v, a); }
int a6(int a, int b) { int v = e1(a); if (h == 0) g = 5; h = b; return e2(v, a); }
int a7(int a, int b) { int v = e1(a); if (b == 0) g = 5; e2(v, a); return e1(a); }
int a8(int a, int b) { int v = e1(a); if (b == 0) g = 5; e2(v, a); return e1(v); }
int a9(int a, int b) { int v = e1(a); if (b == 0) g = 5; return e2(v, b); }
int b1(int a, int b) { int v = e1(a); if (b == 0) g = 5; return e2(b, a); }
int b2(int a, int b) { int v = e1(a); e1(a); if (b == 0) g = 5; return e2(v, a); }
int b3(int a, int b) { int v = e1(a); if (a == 0) g = 5; return e2(v, b); }
int b4(int b, int a) { int v = e1(a); if (b == 0) g = 5; return e2(v, a); }
int b5(int a, int b) { int v = e1(a); if (b) return 0; return e2(v, a); }
int b6(int a, int b) { int v = e0(); if (b) return 0; e1(v); return e2(v, a); }
int b7(int a, int b) { int v = e0(); e1(a); if (b) g = 5; return e2(v, a); }
int b8(int a, int b) { int v = e0(); e1(a); if (h) g = 5; return e2(v, a); }
int b9(int a, int b, int c) { e2(a, b); if (c) g = 5; return e2(a, b); }
int c1(int a, int b, int c) { e2(a, b); if (h) g = 5; return e2(a, b); }
int c2(int a, int b, int c) { e2(a, b); if (h) g = 5; e2(a, b); return e1(c); }
int c3(int a, int b) { int v = h; e1(a); if (b == 0) g = 5; return e2(v, a); }
int c4(int a, int b) { int v = e1(a); g = v; if (b == 0) h = 5; return e1(a); }
