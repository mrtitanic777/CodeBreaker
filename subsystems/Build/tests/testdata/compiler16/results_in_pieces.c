/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int,int); extern int g, h;
int c1(int n) { int i = e0(); if (g) return 3; if (i < n) return 5; return e1(i) + i; }
int c2(int n) { int i = e0(); if (g) h = 3; if (i < n) return 5; return e1(i) + i; }
int c3(int n) { int i = g * 5; e1(3); if (i < n) return 5; return e1(i) + i; }
int c4(int n) { int i = g; e1(3); if (i < n) return 5; return e1(i) + i; }
int c5(int n) { int i = e0(); i++; if (i < n) return 5; return e1(i) + i; }
int c6(int n) { int i = e0(); i += 7; e1(i); if (i < n) return 5; return e1(i) + i; }
int c7(int n) { int i = e0(), k = e0(); if (i < k) return n; return e1(i) + k; }
int c8(int n) { int i = e0(); e1(n); if (i < n) return e1(n); return e1(i) + i; }
int c9(int n) { int i = g + h; e1(3); if (i < n) return 5; return e1(i) + i; }
