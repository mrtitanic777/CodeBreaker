/* switches: /AM /G3s /Oxs; /AM /G3s /Ox; /AL /G3s /Oxs; /AS /G3sw /Ox */
extern int _far _pascal f1(long, int); extern int _far _cdecl f2(int, long); extern int _far _cdecl f4(long, long); extern int f0(void); extern long _far _pascal f3(long); extern long g, h, k; extern unsigned long u, w, z; extern long _near arr[8]; extern long _far *fp; extern long *np, *mp; extern int i, j; extern unsigned m; extern char _far *gp; extern volatile long vl;
void a1(void) { i = (int)((g + h) >> 3); }
void a2(void) { i = (int)((g + h) >> 9); }
void a3(void) { i = (int)((g + h) << j); }
void a4(void) { i = (int)((g + h) << 1); }
void a5(void) { i = (int)(g >> 2); }
void a6(void) { i = (int)(g >> 1); }
void a7(int n) { arr[n] = g << 2; }
void a8(int n) { arr[n] = g << 1; }
void a9(int n) { arr[n] = g >> 1; }
void b1(int n) { arr[n] = g << 9; }
void b2(int n) { arr[n] = g << 13; }
void b3(int n) { arr[n] = g << i; }
void b4(int n) { arr[n] = g * h; }
void b5(int n) { arr[n] = g & h; }
void b6(int n) { arr[n] = (g & h) | k; }
void b7(int n) { arr[n] = g / 10; }
void b8(int n) { arr[n] = g + h; }
void b9(int n) { arr[n] = i; }
int c1(void) { return (int)((g << 3) >> 16); }
int c2(void) { return (int)((g + h + k) >> 16); }
int c3(void) { return f1(g << 3, 1); }
int c4(void) { return f1(g >> 1, 1); }
int c5(void) { if ((g >> 3) == 5) return f0(); return 1; }
int c6(void) { if ((g >> 3) == 0) return f0(); return 1; }
int c7(void) { if ((g << i) > h) return f0(); return 1; }
int c8(void) { if (g / 10 == h) return f0(); return 1; }
int c9(void) { if ((int)(g / 10) == i) return f0(); return 1; }
void d1(void) { g = (h >> 3) + (k >> 3); }
void d2(void) { g = (h >> 3) - k; }
void d3(void) { g = h - (k >> 3); }
void d4(void) { g = h + k * 10; }
void d5(void) { g = -(h >> 3); }
void d6(void) { g = (h >> 3) + i; }
void d7(void) { g = (h + i) >> 3; }
void d8(void) { g = (long)i * 3 >> 3; }
void d9(void) { u = (unsigned long)m * 60 / 7; }
void e1(void) { u = (w + 7) / 8; }
void e2(void) { u = w % 8; }
void e3(void) { g += i; }
void e4(void) { g += m; }
void e5(void) { g -= i; }
void e6(void) { g = h + i; }
void e7(void) { g = i + h; }
void e8(void) { g = h + m; }
void e9(void) { g = i - h; }
