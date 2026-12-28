/* switches: /AM /G2sw /Ox */
extern int g, k; extern int a[]; extern int _far *fp; extern int h(void);
void c1(int _far *p) { if (*p > g) k = 1; }
void c2(int _far *p) { if (g < *p) k = 1; }
void c3(int _far *p, int x) { if (*p == x) k = 1; }
void c4(int _far *p, int x) { if (x == *p) k = 1; }
void c5(int _far *p, int _far *q) { if (*p == *q) k = 1; }
void c6(int i, int j) { if (a[i] == a[j]) k = 1; }
void c7(int i) { if (a[i] > g) k = 1; }
void c8(int i) { if (g > a[i]) k = 1; }
void c9(int x) { if (*fp > x) k = 1; }
void d1(int i, int j) { if (a[i] == g + j) k = 1; }
void d2(int i, int j) { if (g + j == a[i]) k = 1; }
void d3(int i, int _far *p) { if (p[i] > g) k = 1; }
void d4(int i, int _far *p) { if (g > p[i]) k = 1; }
void d5(int *p) { if (*p > g) k = 1; }
void d6(int *p) { if (g > *p) k = 1; }
void d7(int *p, int *q) { if (*q > *p) k = 1; }
void d8(int *p, int *q) { if (*p > *q) k = 1; }
void d9(int *p, int *q) { if (*q == *p) k = 1; }
void e1(int i, int j) { if (a[i] > a[j]) k = 1; }
void e2(int i, int j) { if (a[i] < a[j]) k = 1; }
void e3(char *p, char x) { if (*p == x) k = 1; }
void e4(char *p, int x) { if (*p == x) k = 1; }
void e5(int _far *p, int _far *q) { if (*p > *q) k = 1; }
int e6(int *p) { return *p > g; }
void e7(int *p) { while (*p > g) h(); }
void w1(int *p, int v) { *p = v; }
void w2(int *p) { *p = g; }
void w3(int v, int *p) { *p = v; }
int w4(int *p, int v) { return *p + v; }
int w5(int *p) { return *p & g; }
void w6(int *p, int v) { *p += v; }
void w7(int *p, int v) { *p = v + 1; }
int w8(int *p, int v) { return *p - v; }
int w9(int *p, int v) { return v - *p; }
void x1(int *p) { *p = 5; }
void x2(int *p, int *q) { *p = *q; }
void x3(int *p, int *q) { *q = *p; }
