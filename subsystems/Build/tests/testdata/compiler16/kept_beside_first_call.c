/* switches: /AM /G2s /Oxs */
extern int g1, g2, g3; extern int _far _pascal P1(int); extern int _far _pascal P2(int, int); extern int _far _pascal P3(int, int, int); extern int _far _pascal P4(int, int, int, int); extern void _far _pascal V3(int, int, int);
extern int R3(int, int, int);
int _far _pascal s01(int c, int b, int a) { P3(c, b, a); g1 = c; g2 = c; return 0; }
int _far _pascal s02(int c, int b, int a) { P1(c); P1(b); P1(a); g1 = c; return 0; }
int _far _pascal s03(int c, int b, int a) { P1(c); P2(b, a); g1 = c; return 0; }
int _far _pascal s04(int c, int b, int a) { P4(c, b, a, 1); g1 = c; return 0; }
int _far _pascal s05(int c, int b, int a) { P3(c, b, a); g1 = g2; g3 = c; return 0; }
int _far _pascal s06(int c, int b, int a) { P3(c, b, a); P1(c); return 0; }
int _far _pascal s07(int c, int b, int a) { P3(c, b, a); P2(c, b); return 0; }
int _far _pascal s08(int c, int b, int a) { P3(c + 1, b, a); g1 = c; return 0; }
int _far _pascal s09(int c, int b, int a) { P3(c, b, a); g1 = c + b; return 0; }
int _far _pascal s10(int c, int b, int a) { g1 = a; P2(c, b); g2 = c; return 0; }
int _far _pascal s11(int c, int b, int a) { P2(c, b); P2(c, a); return 0; }
int _far _pascal s12(int c, int b, int a) { P3(c, b, a); return c; }
int _far _pascal s13(int c, int b, int a) { P3(c, c, b); g1 = c; return 0; }
int _far _pascal s14(int c, int b, int a) { P3(c, b, b); g1 = c; return 0; }
int _far _pascal s15(int c, int b, int a) { int u = g3; P3(c, b, u); g1 = c; return 0; }
int _far _pascal s16(int c, int b, int a) { int u = g3; P3(c, b, u); g1 = u; return 0; }
int _far _pascal s17(int c, int b, int a) { P3(c, b, a); return c + b; }
int _far _pascal s18(int c, int b, int a) { g1 = P3(c, b, a); g2 = c; return 0; }
int _far _pascal s19(int c, int b, int a) { return P3(c, b, a) + c; }
int _far _pascal s20(int c, int b, int a) { V3(c, b, a); g1 = c; return 0; }
int _far _pascal s21(int c, int b, int a) { R3(c, b, a); g1 = c; return 0; }
int _far _pascal s22(int c, int b, int a) { R3(c, b, a); g1 = a; g2 = c; return 0; }
int _far _pascal s23(int c, int b, int a) { P3(c, b, a); if (g1) g1 = c; return 0; }
int _far _pascal s24(int c, int b, int a) { P3(c, b, a); if (c) g1 = 1; return 0; }
int _far _pascal s25(int c, int b, int a) { if (g1) { P3(c, b, a); g1 = c; } return 0; }
int _far _pascal s26(int c, int b, int a) { P3(c, b, g3); g1 = c; return 0; }
int _far _pascal s27(int c, int b, int a) { P3(c, b, 1); g1 = c; return 0; }
int _far _pascal s28(int c, int b, int a) { P3(c, b, a); g1 = c; }
int _far _pascal s29(int c, int b, int a) { P3(c, b, a); g1 = c; P3(1, 2, 3); return 0; }
int _far _pascal s30(int c, int b, int a) { P2(c, b); P1(a); g1 = c; return 0; }
int _far _pascal s31(int c, int b, int a) { P2(c, b); P1(a); g1 = b; return 0; }
int _far _pascal s32(int c, int b, int a) { g1 = a; g2 = b; P1(c); g3 = c; return 0; }
int _far _pascal s33(int c, int b, int a) { P3(c, b, a); g1 = c; g2 = c + b; return 0; }
int _far _pascal s34(int c, int b, int a) { P3(c, b, a); g1 = b; g2 = c; return 0; }
int _far _pascal s35(int c, int b, int a) { P3(a, b, c); g1 = b; g2 = c; return 0; }
int _far _pascal s36(int c, int b, int a) { int i, j; i = P1(c); j = P1(b); g1 = i; g2 = j; return 0; }
int _far _pascal s37(int c, int b, int a) { int i; i = P1(c); P1(b); g1 = i; return 0; }
int _far _pascal s38(int c, int b, int a) { int i; i = P1(c); P2(b, a); g1 = i; g2 = c; return 0; }
