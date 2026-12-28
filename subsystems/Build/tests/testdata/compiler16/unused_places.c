/* switches: /AM /G2s /Oxs */
typedef int int2; typedef unsigned uint2; typedef unsigned long uint4;
#define MK_FP(s, o) ((void _far *)(((uint4)(uint2)(s) << 16) | (uint2)(o)))
extern int g; extern int _far _pascal K107(int); extern int _far _pascal K95(void _far *); extern int e1(int); extern char d[];
int _near a1(void) { int i, x; int cs = 0; int ds = 0; i = g; if (i != 0x20 && i == 0) { i = K107(-0x8000); x = K95(MK_FP(cs, (uint2)d)); g = x; K107(i); i = g; } return i; }
int _near a2(void) { int i, x; i = g; if (i != 0x20 && i == 0) { i = K107(-0x8000); x = K95(MK_FP(0, (uint2)d)); g = x; K107(i); i = g; } return i; }
int _near a3(void) { int i, x; i = g; if (i == 0) { i = K107(-0x8000); x = K95(MK_FP(0, (uint2)d)); g = x; K107(i); i = g; } return i; }
int _near a4(void) { int i, x; i = g; if (i == 0) { i = e1(1); x = e1(2); g = x; e1(i); i = g; } return i; }
int _near a5(void) { int i; i = g; if (i == 0) { i = e1(1); g = e1(2); e1(i); i = g; } return i; }
int _near a6(int a) { int ds = 0; int i, j; i = e1(a); j = 0; if (i != 0) { j = K95((void _far *)d); j = K95(MK_FP(ds, j)); } return j; }
int _near a7(int a) { int i, j; i = e1(a); j = 0; if (i != 0) { j = K95((void _far *)d); j = K95(MK_FP(0, j)); } return j; }
int _near a8(int a) { int ds = 0; if (a) { g = K95(MK_FP(ds, a)); } return 0; }
int _near a9(int a) { int cs = 0; if (a) { K95(MK_FP(cs, (uint2)d)); K95(MK_FP(cs, a)); } return 0; }
