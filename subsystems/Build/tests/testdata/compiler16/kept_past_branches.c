/* switches: /AM /G2s /Oxs */
extern int g, h, k; extern int e0(void); extern int e1(int); extern int e2(int,int); extern int _far _pascal p1(int); extern int _far _pascal p2(int,int);
int a1(int a, int b) { e1(a); if (b == 0) g = 5; return e1(a); }
int a2(int a) { e1(a); if (h == 0) g = 5; return e1(a); }
int a3(int a) { int v = e1(a); if (h == 0) g = 5; return e2(a, v); }
int a4(int a) { int v = e1(a); if (h == 0) g = 5; return e2(v, a); }
int a5(int a, int b) { int v = e1(a); if (b == 0) g = 5; return e2(v, a); }
int _pascal b1(int a, int b) { p1(a); if (b == 0) g = 5; return p1(a); }
int _pascal b2(int a) { p1(a); if (h == 0) g = 5; return p1(a); }
int _pascal b3(int a) { int v = p1(a); if (h == 0) g = 5; return p2(a, v); }
int _pascal b4(int a) { int v = p1(a); if (h == 0) g = 5; return p2(v, a); }
int _pascal b5(int a) { p1(a); if (h == 0) g = 5; return p2(a, 3); }
int _pascal b6(int a) { p2(a, 3); if (h == 0) g = 5; return p1(a); }
int _pascal b7(int a) { p2(a, 3); if (h == 0) g = 5; return p2(a, 7); }
int _pascal b8(int a) { p1(a); if (h == 0) g = 5; h = a; return 0; }
int _pascal b9(int a) { p1(a); if (h == 0) return 5; p1(a); return 7; }
int _pascal c1(int a, int b) { p1(a); if (b == 0) return 5; p1(a); return 7; }
int _pascal c2(int a, int b) { p2(a, -20); if (b == 0) g = 5; return p2(a, 7); }
int _pascal c3(int a, int b) { p2(a, b); if (b == 0) g = 5; return p2(a, 7); }
int c4(int a, int b) { e2(a, 5); if (b == 0) g = 5; return e1(a); }
int c5(int a, int b) { e2(5, a); if (b == 0) g = 5; return e1(a); }
int c6(int a, int b) { e1(a); if (b == 0) g = 5; return a; }
int c7(int a, int b) { e1(a); if (b == 0) g = 5; return e2(a, 5); }
