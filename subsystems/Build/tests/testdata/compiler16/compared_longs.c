/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern unsigned long l0(void); extern int g, h; extern unsigned long gl, gm; extern long sg;
int a1(unsigned long a, unsigned long b) { if (a <= b) return 1; return 0; }
int a2(unsigned long a, unsigned long b) { if (a >= b) return 1; return 0; }
int a3(unsigned long a, unsigned long b) { if (a == b) return 1; return 0; }
int a4(void) { if (gl <= gm) return 1; return 0; }
int a5(void) { if (gl > gm) return 1; return 0; }
int a6(void) { if (gl == gm) return 1; return 0; }
int a7(long a) { if (sg < a) return 1; return 0; }
int a8(long a) { if (a < sg) return 1; return 0; }
int a9(unsigned long a) { if (a == gl) return 1; return 0; }
int b1(unsigned long a) { if (gl == a) return 1; return 0; }
int b2(int a) { unsigned long v, w; v = l0(); w = l0(); if (v <= w) return (int)w; return 0; }
int b3(int a) { unsigned long v, w; v = l0(); w = l0(); if (w >= v) return (int)w; return 0; }
int b4(int a) { unsigned long v, w; v = l0(); w = l0(); if (w < v) return (int)w; return (int)v; }
int b5(int a) { unsigned long v; v = l0(); while (1) { unsigned long w; w = l0(); if (v <= w) return (int)w; e0(); } }
int b6(unsigned long *p, unsigned long a) { if (*p <= a) return 1; return 0; }
int b7(unsigned long *p, unsigned long a) { if (a <= *p) return 1; return 0; }
int b8(unsigned long *p) { if (gl <= *p) return 1; return 0; }
int b9(unsigned long *p) { if (*p <= gl) return 1; return 0; }
int c1(unsigned long a) { if (l0() <= a) return 1; return 0; }
int c2(unsigned long a) { if (a <= l0()) return 1; return 0; }
