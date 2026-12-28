/* switches: /AM /G2s /Oxs */
extern int g, h, k, m; extern int _far _pascal P0(void); extern int _far _pascal P1(int); extern int _far _pascal P2(int, int);
int _near _pascal a1(int a, int b) { P0(); if (a > b) h++; return a + b; }
int _near _pascal a2(int a, int b) { P0(); if (b > a) h++; return b + a; }
int _near a3(int a, int b) { P0(); return a + b; }
int _near a4(int a, int b) { P0(); return b + a; }
int _near a5(int a, int b) { P0(); g = a + b; h = a; return b; }
int _near a6(int a, int b) { P0(); g = b + a; h = a; return b; }
int _near a7(int a, int b) { P0(); g = b & a; h = a; return b; }
int _near a8(void) { int x = g, y = h; P0(); if (x > y) k++; return x + y; }
int _near a9(void) { int x = g, y = h; P0(); if (y > x) k++; return y + x; }
int _near b1(void) { int x, y; y = h; x = g; P0(); if (x > y) k++; return x + y; }
int _near b2(void) { int y, x; y = h; x = g; P0(); if (x > y) k++; return x + y; }
int _near b3(int a) { int x = g; P0(); if (x > a) k++; return x + a; }
int _near b4(int a) { int x = g; P0(); if (a > x) k++; return a + x; }
int _near b5(int a) { int x = P0(); P0(); if (a > x) k++; return a + x; }
int _near b6(int a) { int x = P0(); P0(); if (x > a) k++; return x + a; }
int _near b7(void) { int x = P0(), y = P0(); P0(); if (x > y) k++; return x + y; }
int _near b8(void) { int x = P0(), y = P0(); P0(); if (y > x) k++; return y + x; }
int _near b9(int a, int b) { P0(); return a * b; }
int _near c1(int a, int b) { P0(); return b * a; }
int _near c2(int a, int b) { P0(); if (a > g) h++; if (b > g) h++; return a; }
int _near c3(int a, int b) { P0(); if (g > a) h++; if (g > b) h++; return a + b; }
int _near c4(unsigned a, unsigned b) { P0(); if (a > b) h++; return a + b; }
int _near c5(int a, unsigned b) { P0(); if (a > b) h++; return a + b; }
int _near c6(int a, int b) { P0(); while (a > b) { a--; h++; } return a; }
int _near c7(int a, int b) { P0(); while (a < b) { a++; h++; } return a; }
int _near c8(int a, int b) { P0(); do { a++; h++; } while (a < b); return a; }
int _near c9(int a, int b) { P0(); do { a++; h++; } while (b > a); return a; }
int _near d1(int a, int b) { P0(); while (P1(a) && a < b) { a++; } return a; }
int _near d2(int a, int b, int c) { P0(); if (a > c) h++; return a + c; }
int _near d3(int a, int b, int c) { P0(); if (a > b) h++; if (a > c) h++; return a + b + c; }
int _near d4(int a, int b, int c) { P0(); if (c > b) h++; return a; }
