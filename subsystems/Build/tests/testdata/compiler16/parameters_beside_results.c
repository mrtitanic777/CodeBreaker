/* switches: /AM /G2s /Oxs */
extern int g; extern int e1(int); extern int e2(int,int); extern int e0(void);
int a1(int a) { int v; if (a) { v = e1(a); e1(v); e1(v); } return 0; }
int a2(int a) { int v; if (a) { v = e1(a); e1(v); e1(v); } e0(); return 0; }
int a3(int a, int b) { int v; if (a || b) { v = e1(a); e1(v); e1(v); } return 0; }
int a4(int a, int b) { int v; if (a && b) { v = e1(a); e1(v); e1(v); } return 0; }
int a5(int a) { int v; if (a > 5 && a < 9) { v = e1(a); e1(v); e1(v); } return 0; }
int a6(int a) { int v; if (a != 5) { v = e1(a); e1(v); e1(v); } return 0; }
int a7(int a) { if (a > 5 && a < 9) { e1(a); } return 0; }
int a8(int a, int b) { if (a || b) { e1(a); } return 0; }
int a9(int a, int b) { int v = e0(); if (a || b) { e1(a); } return v; }
int b1(int a) { int v = e0(); if (a) { e1(a); } return v; }
int b2(int a) { int v = e0(); int w = e1(5); if (a) { e1(a); } return e2(v, w); }
int b3(int a, int b) { int v = e0(); int w = e1(5); if (a || b) { e1(a); } return e2(v, w); }
int b4(int a, int b) { if (a || b) { g = a; e1(a); } return 0; }
int b5(int a, int b) { int v; if (a || g) { v = e1(a); e1(v); e1(v); } return 0; }
int b6(int a, int b) { int v; if (a || b) { v = e1(5); e1(v); e1(v); } return 0; }
