/* switches: /AM /G2s /Oxs */
typedef unsigned int uint2; typedef int int2;
#define MK_FP(s,o) ((void _far *)(((unsigned long)(uint2)(s) << 16) | (uint2)(o)))
extern int g; extern int2 _near _pascal n1(int2); extern int2 _far _pascal K(void _far *); extern char s1[];
extern uint2 _far _pascal L(int2, int2); extern int2 _far _pascal P5(int2, int2, int2, int2, int2); extern int2 _far _pascal P3(int2, int2, int2);
extern int codebreaker_ds(void);
int2 _near _pascal a1(int2 a) { int2 v, r; int2 d = codebreaker_ds(); v = n1(a); r = 0; if (v != 0) { r = K(s1); r = K(MK_FP(d, r)); } return r; }
int2 _far _pascal b1(int2 e, int2 d, int2 a) { int2 i; i = P3(e, d, a); *((char _far *)MK_FP(e, (d + a))) = 0; return i; }
int2 _far _pascal b2(int2 e, int2 d, int2 a) { int2 i; i = P3(e, d, a); *((char _far *)MK_FP(e, d)) = 0; return i; }
int2 _far _pascal b3(int2 e, int2 d, int2 a) { P3(e, d, a); *((char _far *)MK_FP(e, (d + a))) = 0; return 0; }
int2 _far _pascal b4(int2 e, int2 d, int2 a) { int2 i; i = P3(e, d, a); return i + e + d; }
int2 _far _pascal b5(int2 e, int2 d, int2 a) { int2 i; i = P3(e, d, a); g = e + d; return i; }
int2 _far _pascal b6(int2 e, int2 d, int2 a) { uint2 u; int2 i; u = L(e, d); if (u < (uint2)a) a = u; i = P3(e, d, a); return i; }
int2 _far _pascal b7(int2 e, int2 d, int2 a) { uint2 u; u = L(e, d); if (u < (uint2)a) a = u; P3(e, d, a); return 0; }
int2 _far _pascal b8(int2 e, int2 d, int2 a) { uint2 u; u = L(e, e); if (u < (uint2)a) a = u; P3(d, d, a); return 0; }
int2 _far _pascal b9(int2 e, int2 d, int2 a) { uint2 u; int2 i; u = L(e, d); if (u < (uint2)a) a = u; i = P3(e, d, a); g = a; return i; }
int2 _far _pascal c1(int2 e, int2 d, int2 a) { uint2 u; u = L(1, 2); if (u < (uint2)a) a = u; return P3(1, 2, a); }
int2 _far _pascal c2(int2 e, int2 d, int2 a) { uint2 u; u = L(1, 2); if (u < (uint2)a) a = u; return P3(1, a, a); }
int2 _far _pascal c3(int2 e, int2 d, int2 a) { uint2 u; u = L(1, 2); if (u < (uint2)a) g = u; return P3(1, 2, a); }
int2 _far _pascal c4(int2 e, int2 d, int2 a) { uint2 u; u = L(e, d); if (u < (uint2)a) a = u; return L(e, a); }
int2 _far _pascal c5(int2 e, int2 d, int2 a) { uint2 u; u = L(e, d); if (u < 7) a = u; return L(e, a); }
