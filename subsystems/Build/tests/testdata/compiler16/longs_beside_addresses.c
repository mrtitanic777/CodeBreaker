/* switches: /AM /G2s /Oxs */
/* switches: /AM /G2sw /Oxs */
extern int g, h; extern long lg; extern long _far _pascal L0(void); extern long _far _pascal L2(int, int); extern int _far _pascal P1(int); extern long _far _pascal LA(int _far *); extern void _far _pascal V0(void); extern int _far _pascal P0(void);
long _near a1(void) { long v = L0(); if (v == 0) v = L2(1, 2); return v; }
long _far a2(void) { long v = L0(); if (v == 0) v = L2(1, 2); return v; }
long _near a3(void) { int a[3]; long v = LA(a); if (v == 0) v = L2(a[1], a[0]); return v; }
long _near a4(void) { int a; long v = LA(&a); if (v == 0) v = L2(1, a); return v; }
long _near a5(void) { int a[3]; long v; a[1] = g; a[2] = h; v = L0(); if (v == 0) v = L2(a[1], a[0]); return v; }
long _near a6(void) { int a; long v = LA(&a); return v; }
long _near a7(void) { int a; long v = LA(&a); V0(); g = (int)v; return 3; }
int _near a8(void) { int a; int v = P0(); LA(&a); g = v; return 3; }
int _near a9(void) { int a; int v = P0(); if (v == 0) v = P1(2); LA(&a); return 3; }
int _near b1(void) { int a; int v; LA(&a); v = P0(); if (v == 0) v = P1(2); return v; }
long _near b2(void) { int a; long v; LA(&a); v = L0(); if (v == 0) g = 1; return v; }
long _near b3(void) { int a; long v; LA(&a); v = L0(); if (v == 0) return 6; return v; }
int _near b4(void) { int a; long v; LA(&a); v = L0(); if (v == 0) return 6; return (int)v; }
long _near b5(void) { int a[3]; long v; v = L0(); if (v == 0) v = L2(1, 2); g = a[P0()]; return v; }
long _near b6(int p) { long v; LA(&p); v = L0(); if (v == 0) v = L2(1, 2); return v; }
long _near b7(void) { int a; long v; v = L0(); if (v == 0) v = L2(1, 2); LA(&a); return 5; }
int _near b8(void) { long v, w; LA((int _far *)&w); v = L0(); if (v == 0) v = L2(1, 2); return (int)w; }
