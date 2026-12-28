/* switches: /AM /G2s /Oxs */
extern int g, h, k; extern int e0(void); extern int e1(int); extern int e2(int,int); extern int _pascal p1(int);
int a1(void) { int a = e0(); g = a; e1(a); return e1(a); }
int a2(void) { int a = e0(); g = a; if (h) return 0; e1(a); return e1(a); }
int a3(void) { int a = e0(); g = a; if (h) return 0; e1(g); return e1(a); }
int a4(void) { int a = e0(); g = a; h = a; e1(a); return e1(a); }
int a5(void) { int a = e0(); g = a; h = a; if (k) return 0; k = a; return e1(a); }
int a6(void) { int a = e0(); if (k) return 0; g = a; e1(a); return e1(a); }
int a7(void) { int a = e0(); if (k) return 0; g = a; if (h) return 0; e1(a); return e1(a); }
int a8(void) { int a = e0(); if (k) return 0; if (h) return 0; e1(a); return e1(a); }
int a9(void) { int a = e0(); g = a; if (a == 5) return 0; e1(a); return e1(a); }
int b1(void) { int a = e0(); g = a; if (a == 5) h = 7; e1(a); return e1(a); }
int b2(void) { int a = e0(); if (a == 5) h = 7; e1(a); return e1(a); }
int b3(void) { int a = e0(); if (a == 5) { h = 7; k = 8; } g = a; e1(a); return e1(a); }
int b4(void) { int a = e0(); g = a; if (h == a) return 0; e1(a); return e1(a); }
int b5(void) { g = e0(); if (g == 5) return 0; h = g; e1(g); return e1(g); }
int b6(void) { g = h = e0(); if (k) return 0; k = g; return e1(h); }
int b7(void) { g = h = e0(); if (k) return 0; k = h; return e1(g); }
int b8(int a) { a = e0(); if (a < 5) return 0; return e1(a); }
int b9(int a) { a = e0(); if (a < 5) return 0; g = 5; e1(a); return e1(a); }
int c1(int a) { a = e0(); if (a == 0) return 0; return e1(a); }
int c2(int a) { int v = e0(); if (v < 5) return 0; return e1(v); }
int c3(int a) { a = e0(); return e1(a); }
int c4(int a) { a = g; if (a < 5) return 0; return e1(a); }
int c5(int a) { if (a == 7) a = e0(); if (a < 5) return 0; return e1(a); }
