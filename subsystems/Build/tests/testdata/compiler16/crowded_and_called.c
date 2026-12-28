/* switches: /AM /G2s /Oxs */
extern int g, h, k; extern int e0(void); extern int e1(int); extern int e2(int,int);
int g1(int a, int b) { int v = e1(a); if (v == 0) { if (b == 0) return 0; e1(b); } return e1(v); }
int g2(int a, int b) { int v = e1(a); if (v == 0) { if (b == 0) return 0; e1(b); } return e2(v, a); }
int g3(int a, int b) { int v = e1(a); if (v == 0) { e1(b); } return e2(v, a); }
int g4(int a, int b) { int v = e1(a); if (h == 0) { e1(b); } return e2(v, a); }
int g5(int a, int b) { int v = e1(a); if (h == 0) { e1(b); } return e1(v); }
int g6(int a, int b) { int v = e0(); if (a == 0) { e1(b); } return e1(v); }
int g7(int a, int b) { int v = e0(); if (v == 0) { e1(a); e1(b); } return e1(v); }
int g8(int a, int b, int c) { e1(a); if (h) e1(b); if (k) e1(c); return e1(a); }
int g9(int a, int b, int c) { e1(a); if (h) { e1(b); e1(c); } return e1(a); }
int h1(int a, int b, int c) { if (h) { e1(b); e1(c); } e1(a); return e1(a); }
int h2(int a, int b, int c) { if (h) { e1(b); if (k) return 5; e1(b); } return e2(a, c); }
int h3(int a, int b, int c) { if (h) { e1(b); if (k) g = 5; e1(b); } return e2(a, c); }
int h4(int a, int b, int c) { if (h) { e1(b); if (k) return 7; g = b; } return e2(a, c); }
int h5(int a, int b, int c) { e1(b); if (k) return 7; g = b; if (h) g = 5; return e2(a, c); }
