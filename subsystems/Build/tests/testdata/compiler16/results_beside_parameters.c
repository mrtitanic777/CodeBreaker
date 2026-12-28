/* switches: /AM /G2s /Oxs; /AM /G2sw /Oxs */
typedef unsigned int uint2; typedef int int2;
#define MK_FP(s,o) ((void _far *)(((unsigned long)(uint2)(s) << 16) | (uint2)(o)))
extern int g; extern int2 _near _pascal n1(int2); extern int2 _far _pascal K(void _far *); extern char s1[];
extern uint2 _far _pascal L(int2, int2); extern int2 _far _pascal P5(int2, int2, int2, int2, int2);
int2 _near _pascal a1(int2 a) { int2 v, r; v = n1(a); r = 0; if (v != 0) { r = K(s1); r = K(MK_FP(0, r)); } return r; }
int2 _near _pascal a2(int2 a) { int2 r; int2 d = 0; r = 0; if (n1(a) != 0) { r = K(s1); r = K(MK_FP(d, r)); } return r; }
int2 _near _pascal a3(int2 a) { int2 r; r = K(s1); r = K(MK_FP(0, r)); return r; }
int2 _near _pascal a4(int2 a) { int2 r; int2 d; r = K(s1); r = K(MK_FP(d, r)); return r; }
int2 _near _pascal a5(int2 a) { int2 v, r; int2 d; v = n1(a); r = 0; if (v != 0) { r = K(s1); r = K(MK_FP(d, r)); } return r; }
int2 _near _pascal a6(int2 a) { int2 v, r; int2 d = g; v = n1(a); r = 0; if (v != 0) { r = K(s1); r = K(MK_FP(d, r)); } return r; }
int2 _near _pascal a7(int2 a) { int2 v, r; v = n1(a); r = 0; if (v != 0) { r = K(s1); r = L(0, r); } return r; }
int2 _near _pascal a8(int2 a) { int2 v, r; v = n1(a); r = 0; if (v != 0) { r = K(s1); r = L(r, 0); } return r; }
/* a result compared with a parameter and then the parameter's value */
int2 _far _pascal b1(int2 e, int2 d, int2 c, int2 b, int2 a) { uint2 u; int2 i; u = L(c, b); if (u < (uint2)a) a = u; i = P5(e, d, c, b, a); *((char _far *)MK_FP(e, (d + a))) = 0; return i; }
int2 _far _pascal b2(int2 b, int2 a) { uint2 u; u = L(b, b); if (u < (uint2)a) a = u; return P5(b, b, b, b, a); }
int2 _far _pascal b3(int2 b, int2 a) { uint2 u; u = L(b, b); if (u < (uint2)a) a = u; return a; }
int2 _far _pascal b4(int2 b, int2 a) { int2 u; u = L(b, b); if (u < a) g = u; return a; }
int2 _far _pascal b5(int2 b, int2 a) { int2 u; u = L(b, b); if (u < a) return 3; return 4; }
int2 _far _pascal b6(int2 b, int2 a) { int2 u; u = L(b, b); if (u < g) g = u; return 4; }
int2 _far _pascal b7(int2 e, int2 d, int2 a) { int2 i; i = P5(e, d, 1, 2, a); *((char _far *)MK_FP(e, (d + a))) = 0; return i; }
int2 _far _pascal b8(int2 e, int2 d, int2 a) { L(e, d); L(e, d); return a; }
