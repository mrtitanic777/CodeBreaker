/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int,int); extern int g, h;
int a1(int n) { int i, s = 0; for (i = 0; i < n; i++) s += e1(i); return s; }
int a2(int n) { int i, s = 0; for (i = 0; n > i; i++) s += e1(i); return s; }
int a3(int n) { int i, s = 0; for (i = 5; i < n; i++) s += e1(i); return s; }
int a4(int n) { int i, s = 0; for (i = e0(); i < n; i++) s += e1(i); return s; }
int a5(int n) { int i, s = 0; i = e0(); while (1) { s += e1(i); i = e1(i); if (i < n) break; } return s; }
int a6(int n) { int i, s = 0; i = e0(); s = e1(i); if (i < n) return 5; return s + i; }
int a7(int n) { int i = 0, s = e1(5); if (g) i = e0(); if (i < n) return 5; return s + i; }
int a8(int n) { int i = 0; if (g) i = e0(); if (i < n) return 5; return e1(i) + i; }
int a9(int n, int a) { int s = e1(a); if (a < n) return s; return e1(a); }
int b1(int n, int a) { int s = e1(a); if (n < a) return s; return e1(a); }
int b2(int n, int a) { int s = e1(a); if (n == a) return s; return e1(a); }
