/* switches: /AM /G2s /Oxs; /AS /G2s /Ox */
typedef int int2; typedef unsigned uint2; typedef unsigned long uint4;
#define MK_FP(s, o) ((void _far *)(((uint4)(uint2)(s) << 16) | (uint2)(o)))
extern int g, h; extern long gl; extern int _far _pascal K95(void _far *); extern int e1(int); extern int e2(int, int); extern long l1(int); extern char d[];
int b1(void) { long v; v = gl; return e2((int)v, (int)(v >> 16)); }
int b2(int a) { long v; v = gl; return e2((int)v, (int)(v >> 16)); }
int b3(void) { int cs = 0; K95(MK_FP(cs, (uint2)d)); return 0; }
int b4(int a) { int cs = 0; K95(MK_FP(cs, (uint2)d)); return 0; }
int b5(int a) { int cs = 0; g = a; K95(MK_FP(cs, (uint2)d)); return 0; }
int b6(void) { int cs = 5; e1(cs); return cs; }
int b7(int a) { int cs = 5; e1(cs); return cs; }
long b8(int a) { long v; v = l1(a); if (v == 0) { g = 1; e1(a); v = l1(3); } return v; }
long b9(int a) { long v; v = l1(a); if ((v >> 16) == 0) { e1(a); v = l1(3); } return v; }
long c1(int a) { long v; v = l1(a); if (v == 0) { e1((int)(v >> 16)); } return v; }
int c2(int a) { long v; v = l1(a); if (v == 0) { e1(a); v = l1(3); } return (int)(v >> 16); }
int c3(int a) { long v; v = l1(a); if (v == 0) { e1(a); v = l1(3); } return (int)v; }
int c4(void) { long v; v = l1(5); if (v == 0) { e1(6); v = l1(3); } return (int)v; }
