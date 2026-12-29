/* switches: /AM /G3s /Ox ; /AS /G3s /Ox */
long g, h, k; int i, j, ar[5]; long lr[5]; char c;
extern void f1(int); extern void f3(int, int); extern long fl(void); extern int fi(void);
void a1(void) { i = (int)(g / 10) + j; }
int a2(void) { return (int)(g / 10) + j; }
int a3(int x) { return (int)(g / 10) + x; }
void a4(void) { f1((int)(g / 10) + 1); }
void a5(void) { f3((int)(g / 10), 5); }
void a6(void) { f3(5, (int)(g / 10)); }
int a7(void) { if ((int)(g / 10) == i) return 5; return 6; }
int a8(void) { int x = (int)(g / 10); f1(x); return x; }
int a9(void) { int x = (int)(g / 10); return x * x; }
void b1(void) { i = ar[(int)(g / 10)]; }
int b2(void) { return ar[(int)(g / 10)]; }
void b3(void) { ar[(int)(g / 10)] = 5; }
void b4(void) { c = (char)(g / 10); }
int b5(void) { return (char)(g / 10); }
void b6(void) { i += (int)(g / 10); }
void b7(void) { i = (int)(g / 10) * 2; }
int b8(void) { return (int)(g / 10) * 2; }
void b9(void) { i = (int)(g / 10) & 7; }
void c1(void) { if ((int)(g / 10)) i = 1; }
void c2(void) { if (g / 10) i = 1; }
void c3(void) { while ((int)(g / 10) > i) i++; }
void c4(void) { f1(i); i = (int)(g / 10); }
void c5(void) { i = (int)(g / 10); f1(i); }
void c6(int x) { if (x) i = (int)(g / 10); else i = 5; }
int c7(int x) { if (x) return (int)(g / 10); return 5; }
void c8(void) { i = (int)(g / 10); j = (int)(h / 10); }
void c9(void) { i = (int)(g / 10); h = g / 7; }
void d1(void) { h = g / 7; i = (int)(g / 10); }
void d2(void) { i = (int)(g / 10) - (int)(g / 7); }
void d3(void) { i = (int)(lr[i] / 10); }
void d4(void) { i = (int)(g / lr[i]); }
int d5(void) { return (int)(g / lr[i]); }
long d6(void) { return g / lr[i]; }
void d7(void) { h = g / i; }
void d8(void) { i = (int)(g / i); }
void d9(void) { h = (g + 1) / 10; }
void e1(void) { h = g * h / 10; }
int e2(void) { return (int)(g * h / 10); }
long e3(long *p) { return *p / 10; }
void e4(void) { i = (int)(g / (h + 1)); }
void e5(void) { h = g / (h + 1); }
void e6(void) { i = (int)(g % h); }
void e7(int n) { h = g / n; }
void e8(int n) { h = g * n; }
void e9(void) { i = (int)(g / 10); f1(5); }
