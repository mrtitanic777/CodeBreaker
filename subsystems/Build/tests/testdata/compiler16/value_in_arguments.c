/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern unsigned far pascal ext(void);
extern int e0(void); extern long el(void);
extern int far pascal p3(int, int, int);
extern int c3(int, int, int);
extern int cl(int, long, int);
extern int g; extern int t[]; extern long gl;
int a2(void) { unsigned u; u = ext(); return u >> 8; }
int b1(int a, int b) { int l; l = e0(); return p3(a, b, l); }
int b2(int a, int b) { int l; l = e0(); return p3(l, a, b); }
int b3(int a, int b) { int l; l = e0(); return p3(a, l, b); }
int b4(int a, int b) { int l; l = e0(); return c3(a, b, l); }
int b5(int a, int b) { int l; l = e0(); return c3(l, a, b); }
int b6(int a, int b) { int l; l = e0(); return c3(a, l, b); }
int b7(int a) { int l; l = e0(); return p3(a, g, l); }
int b8(int a) { int l; l = e0(); return p3(g, a, l); }
int b9(int a) { int l; l = e0(); return p3(a + 1, a, l); }
int c1(int a, int b) { long l; l = el(); return cl(a, l, b); }
int c2(int a) { int l; l = e0(); return c3(l, g, a); }
void c4(int a) { int l; l = a + g; p3(a, 1, l); }
void c5(int *a) { int l; l = *a; p3(1, 2, l); }
void c6(int *a) { int l; l = *a; e0(); p3(1, 2, l); }
int c7(int a) { int l, m; l = e0(); m = ext(); return p3(a, l, m); }
int c8(int a) { int l; l = e0(); return p3(a, 1, l) + 1; }
int c9(int a) { int l; l = e0(); if (p3(a, 1, l)) return 3; return 4; }
void d1(int a) { int l; l = e0(); p3(a, 1, l + 2); }
void d2(int a) { int l; l = e0(); g = p3(a, 1, l); }
void d3(int a) { int l; a++; l = e0(); p3(a, a, l); }
