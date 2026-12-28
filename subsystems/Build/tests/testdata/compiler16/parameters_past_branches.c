/* switches: /AM /G2s /Oxs */
extern int g, h, k; extern int e0(void); extern int e1(int); extern int e2(int,int); extern long _far _pascal pl(int,int); extern long _far _pascal pm(int,int,int,int); extern int _far _pascal p2(int,int); extern int _far _pascal p4(int,int,int,int);
#define MK(s,o) ((char _far *)(((unsigned long)(unsigned)(s) << 16) | (unsigned)(o)))
int _far _pascal a1(int a2, int a1) { long v; unsigned u; v = pl(a2, -20); if (a1 == 0) u = (unsigned)v & 0xffef; else u = (unsigned)v | 0x10; v = pm(a2, -20, (int)((unsigned long)v >> 16), u); return (int)v; }
int _far _pascal b1(int a2, int a1) { int v; unsigned u; v = p2(a2, -20); if (a1 == 0) u = v & 0xffef; else u = v | 0x10; return p4(a2, -20, v, u); }
int _far _pascal b2(int a2, int a1) { int v = p2(a2, -20); if (a1 == 0) g = 5; return p2(a2, v); }
int _far _pascal b3(int a2, int a1) { int v = p2(a2, -20); if (a1 == 0) g = 5; else g = 6; return p2(a2, v); }
int _far _pascal b4(int a2, int a1) { int u; p2(a2, -20); if (a1 == 0) u = 5; else u = h; return p2(a2, u); }
int _far _pascal b5(int a2, int a1) { long v = pl(a2, -20); if (a1 == 0) g = 5; else g = 6; return p2(a2, (int)v); }
int _far _pascal b6(int a2, int a1) { long v = pl(a2, -20); return p4(a2, -20, (int)((unsigned long)v >> 16), (int)v); }
int _far _pascal b7(int a2, int a1) { int v; unsigned u; v = p2(a2, -20); if (a1 == 0) u = v & 0xffef; else u = v | 0x10; return p2(a2, u); }
int _far _pascal b8(int a2, int a1) { int u; u = p2(a2, -20); if (a1 == 0) u &= 0xffef; else u |= 0x10; return p2(a2, u); }
int _far _pascal b9(int a2, int a1) { int u; u = p2(a2, -20); if (a1 == 0) u &= 0xffef; return p2(a2, u); }
int _far _pascal c1(int a5, int a4, int a3, int a2, int a1) { unsigned u; int i; u = p2(a3, a2); if (u < (unsigned)a1) a1 = u; i = p4(a5, a4, a3, a1); *MK(a5, a4 + a1) = 0; return i; }
int _far _pascal c2(int a5, int a4, int a1) { int i; i = p4(a5, a4, 3, a1); *MK(a5, a4 + a1) = 0; return i; }
int _far _pascal c3(int a5, int a4, int a1) { int i; i = p4(a5, a4, 3, a1); *MK(a5, a4) = 0; return i; }
int _far _pascal c4(int a5, int a4, int a1) { p4(a5, a4, 3, a1); *MK(a5, a4 + a1) = 0; return 0; }
int _far _pascal c5(int a5, int a4, int a1) { p4(a5, a4, 3, 6); g = a5; h = a4 + a1; return 0; }
int _far _pascal c6(int a5, int a4, int a1) { p4(a5, a4, 3, a1); g = a5; h = a4; k = a1; return 0; }
int _far _pascal c7(int a5, int a4, int a1, int a2) { p4(a5, a4, a2, a1); g = a5; h = a4; k = a1; return 0; }
int _far _pascal c8(int a5, int a4, int a1, int a2) { p4(a5, a4, a2, a1); g = a5; h = a4; return 0; }
int _far _pascal c9(int a5, int a4, int a1, int a2) { p4(a5, a4, a2, a1); g = a5; return 0; }
