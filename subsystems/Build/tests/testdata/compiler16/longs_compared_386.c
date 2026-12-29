/* switches: /AM /G3s /Oxs; /AM /G3s /Ox; /AL /G3s /Oxs; /AS /G3sw /Ox */
extern int _far _pascal f1(long, int); extern int _far _cdecl f2(int, long); extern int f0(void); extern long _far _pascal f3(long); extern long g, h, k; extern unsigned long u, w, z; extern long _near arr[8]; extern long _far *fp; extern long *np; extern int i; extern unsigned m; extern char c;
/* comparisons */
int a1(void) { if (g == h) return f0(); return 2; }
int a2(void) { if (g < h) return f0(); return 2; }
int a3(void) { if (u < w) return f0(); return 2; }
int a4(void) { if (u > w) return f0(); return 2; }
int a5(void) { if (u >= 5) return f0(); return 2; }
int a6(void) { if (g >= 5) return f0(); return 2; }
int a7(void) { if (g < 0) return f0(); return 2; }
int a8(void) { if (g >= 0) return f0(); return 2; }
int a9(void) { if (g > 0) return f0(); return 2; }
int b1(void) { if (g != 0) return f0(); return 2; }
int b2(void) { if (g == 70000L) return f0(); return 2; }
int b3(void) { if (g == -1) return f0(); return 2; }
int b4(long _far *q) { if (*q == g) return f0(); return 2; }
int b5(long _far *q) { if (*q) return f0(); return 2; }
int b6(long _far *q) { if (*q == 5) return f0(); return 2; }
int b7(long _far *q, long _far *p) { if (*q == *p) return f0(); return 2; }
int b8(long *q) { if (*q == g) return f0(); return 2; }
int b9(long *q, long *p) { if (*q < *p) return f0(); return 2; }
int c1(int n) { if (arr[n] == g) return f0(); return 2; }
int c2(int n) { if (arr[n] == 3) return f0(); return 2; }
int c3(int n, int j) { if (arr[n] > arr[j]) return f0(); return 2; }
int c4(long x) { if (x + 1 == g) return f0(); return 2; }
int c5(long x, long y) { if (x + y == g) return f0(); return 2; }
int c6(long x, long y) { if (x - y > 0) return f0(); return 2; }
int c7(long x, long y) { if (x - y) return f0(); return 2; }
int c8(long x, long y) { if (x & y) return f0(); return 2; }
int c9(long x) { if (x & 4) return f0(); return 2; }
int d1(long x) { if (x & 0x40000L) return f0(); return 2; }
int d2(long x) { if (x & 0x40001L) return f0(); return 2; }
int d3(long x) { if ((x & 0xF0000001L) == 5) return f0(); return 2; }
int d4(long x) { if ((x & 0xFF) == 5) return f0(); return 2; }
int d5(int n) { if (g == n) return f0(); return 2; }
int d6(void) { if (u == m) return f0(); return 2; }
int d7(void) { if (f3(1L) == g) return f0(); return 2; }
int d8(void) { if (f3(1L)) return f0(); return 2; }
int d9(void) { if (f3(1L) > 5) return f0(); return 2; }
int e1(void) { return g == h; }
int e2(void) { return !g; }
int e3(void) { return g != 0; }
int e4(long x, long y) { while (x < y) { f0(); x += 7; } return 3; }
int e5(long x) { if (x > 1 && x < 100) return f0(); return 2; }
int e6(long x) { if (x == 1 || x == 9) return f0(); return 2; }
int e7(long x) { return x > g ? 7 : 9; }
int e8(void) { if (fp == 0) return f0(); return 2; }
int e9(long _far *q) { if (fp == q) return f0(); return 2; }
int h1(long _far *q) { if (fp < q) return f0(); return 2; }
int h2(void) { if (u) return f0(); return 2; }
int h3(void) { if (u > 0) return f0(); return 2; }
int h4(void) { if (-g == h) return f0(); return 2; }
int h5(void) { if (g * h == k) return f0(); return 2; }
int h6(void) { if ((g << 3) == k) return f0(); return 2; }
int h7(void) { if ((g << 3)) return f0(); return 2; }
int h8(void) { if (g == h && h == k) return f0(); return 2; }
int h9(void) { if (u >= 0x10000L) return f0(); return 2; }
int k1(void) { if (u >= 0x8000L) return f0(); return 2; }
