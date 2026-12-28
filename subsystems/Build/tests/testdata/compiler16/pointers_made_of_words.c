/* switches: /AM /G2s /Oxs */
typedef unsigned uint2; typedef unsigned long uint4; typedef int int2;
#define MK_FP(s, o) ((void __far *)(((uint4)(uint2)(s) << 16) | (uint2)(o)))
extern int g; extern char gs[]; extern int _near _pascal n1(int); extern int _far _pascal ef(void _far *); extern int _far _pascal p1(int); extern int e2(int, int);
int _near _pascal a1(int2 a) { int2 v; int2 r; int2 s = 0; v = n1(a); r = 0; if (v != 0) { r = ef(gs); r = ef(MK_FP(s, r)); } return r; }
int _near _pascal a2(int2 a) { int2 v; int2 r; v = n1(a); r = 0; if (v != 0) { r = ef(gs); r = ef(MK_FP(0, r)); } return r; }
int _near _pascal a3(int2 a) { int2 v; int2 r; v = n1(a); r = 0; if (v != 0) { r = ef(gs); r = ef((void _far *)(((uint4)(uint2)0 << 16) | (unsigned)r)); } return r; }
int _near a4(int2 a) { int2 v; int2 r; v = n1(a); r = 0; if (v != 0) { r = ef(gs); r = ef(MK_FP(0, r)); } return r; }
int _near _pascal a5(int2 a) { int2 v; int2 r; v = n1(a); r = 0; if (v) { r = p1(5); r = ef(MK_FP(0, r)); } return r; }
int _near _pascal a6(int2 a) { int2 r; if (a) return 5; r = p1(5); return ef(MK_FP(0, r)); }
int _near _pascal a7(int2 a) { int2 r; r = a; if (a) r = p1(5); return ef(MK_FP(0, r)); }
int _near _pascal a8(int2 a) { return ef(MK_FP(0, 5)); }
int _near _pascal a9(int2 a) { return ef(MK_FP(0, a)); }
int _near _pascal b1(int2 a) { g = a; return ef(MK_FP(0, a)) + a; }
int _near _pascal b2(int2 a) { g = a; e2(a,a); return ef(MK_FP(0, a + 1)) + a; }
