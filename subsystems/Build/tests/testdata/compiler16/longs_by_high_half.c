/* switches: /AM /G2s /Oxs; /AM /G3s /Ox */
/* Longs compared with a number that only the high half has to do with: no low half is above FFFFh, none is below 0. And longs that get a new
   value before the comma of a test. */
extern long f(int);
extern unsigned long u(int);
extern long m;
extern unsigned long n;
extern int g1, g2;

int a1(int h) { long v; v = f(h); if (-1 < v) return 1; return 2; }
int a2(int h) { long v; v = f(h); if (v <= -1) return 1; return 2; }
int a3(int h) { long v; v = f(h); if (v > 0x4FFFFL) return 1; return 2; }
int a4(int h) { long v; v = f(h); if (v <= 0x4FFFFL) return 1; return 2; }
int a5(int h) { long v; v = f(h); if (v >= 0x50000L) return 1; return 2; }
int a6(int h) { long v; v = f(h); if (v < 0x50000L) return 1; return 2; }
int a7(int h) { long v; v = f(h); if (v < -0x50000L) return 1; return 2; }
int a8(int h) { long v; v = f(h); if (v > 0x7FFEFFFFL) return 1; return 2; }
int b1(int h) { unsigned long v; v = u(h); if (v > 0xFFFFL) return 1; return 2; }
int b2(int h) { unsigned long v; v = u(h); if (v <= 0xFFFFL) return 1; return 2; }
int b3(int h) { unsigned long v; v = u(h); if (v >= 0x10000L) return 1; return 2; }
int b4(int h) { unsigned long v; v = u(h); if (v < 0x10000L) return 1; return 2; }
int b5(int h) { unsigned long v; v = u(h); if (v > 0x4FFFFL) return 1; return 2; }
int b6(int h) { unsigned long v; v = u(h); if (v < 0x80000000L) return 1; return 2; }
int c1(void) { if (m > -1) return 1; return 2; }
int c2(void) { if (m > 0x4FFFFL) return 1; return 2; }
int c3(void) { if (m < 0x50000L) return 1; return 2; }
int c4(void) { if (n <= 0xFFFFL) return 1; return 2; }
int c5(void) { if (n >= 0x50000L) return 1; return 2; }
void c6(void) { while (m > 0xFFFFL) m -= f(1); }
int c7(long v) { return v > -1 && v <= 0x1FFFFL; }

int d1(int h) { long v; if (h && (v = f(h), v == 0)) return 1; return 2; }
int d2(int h) { long v; if (h && (v = m, v == 0)) return 1; return 2; }
int d3(int h) { long v; if (v = f(h), v > 5) return 1; return 2; }
int d4(int h) { long v; while (v = f(h), v != 0) g1 = (int)v; return 2; }
int d5(int h) { long v; v = f(h); g1 = (int)v; if (v > -1 && (v = f(h), v == 0)) return 1; return 2; }
int d6(int h) { long v; v = f(h); g1 = (int)v; g2 = (int)(v >> 16); if (v > -1) return 1; return 2; }
