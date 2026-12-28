/* switches: /AM /G2s /Oxs */
/* switches: /AM /G2s /Ox */
extern int g, h, k, m; extern int _far _pascal P0(void); extern int _far _pascal P1(int); extern int _far _pascal P2(int, int);
int _near a1(int a, int b) { P0(); if (a > b) h++; return a + b; }
int _near a2(int a, int b) { P0(); if (a < b) h++; return a + b; }
int _near a3(int a, int b) { P0(); if (a == b) h++; return a + b; }
int _near a4(int a, int b) { P0(); if (b > a) h++; return a + b; }
int _near a5(int a, int b) { P0(); if (b < a) h++; return a + b; }
int _near a6(int a, int b) { P0(); if (b == a) h++; return a + b; }
int _near a7(int a, int b) { P0(); if (a > b) h++; return a - b; }
int _near a8(int a, int b) { P0(); if (a > b) h++; return b; }
int _near a9(int a, int b) { P2(a, b); if (a > b) h++; return a + b; }
int _near b1(int a, int b) { P2(b, a); if (a > b) h++; return a + b; }
int _near b2(int a, int b) { P0(); if (a > b) h++; P0(); return a + b; }
int _near b3(int a, int b, int c) { P0(); if (a > b) h++; if (b > c) h++; return a + b + c; }
int _near b4(int a, int b) { P0(); if (a + 1 > b) h++; return a + b; }
int _near b5(int a, int b) { P0(); if (a > b + 1) h++; return a + b; }
int _near b6(int a, int b) { P0(); if (a + b > 3) h++; return a + b; }
int _near b7(int a, int b) { P0(); if (a - b > 3) h++; return a + b; }
int _near b8(int a, int b) { P0(); g = a > b; return a + b; }
int _near b9(int a, int b) { P0(); if (a > 3 && a > b) h++; return a + b; }
int _near c1(int a, int b) { int n = P0(); if (n > a) h++; return n + b; }
int _near c2(int a, int b) { int n = P0(); if (a > n) h++; P0(); return n + a; }
int _near c3(int a, int b) { int n = P0(); if (n > a) h++; P0(); return n + a; }
int _near c4(int a, int b) { int n = 0; while (g) { n += P0(); if (n > a) return n; } return 0; }
int _near c5(int a, int b) { int n = 0; while (g) { n += P0(); if (a > n) return n; } return 0; }
int _near c6(int a, int b) { int n = 0; while (g) { n += P0(); h = 2; if (n > a) return n; } return 0; }
int _near c7(int a, int b) { int n = 0; while (g) { n = P0(); if (n > a) return n; } return 0; }
int _near c8(int a, int b) { int n = g; P0(); n += h; if (n > a) k = 3; P0(); return n + a; }
int _near c9(int a, int b) { int n = g; P0(); n++; if (n > a) k = 3; P0(); return n + a; }
