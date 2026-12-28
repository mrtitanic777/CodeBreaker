/* switches: /AM /G2s /Oxs */
extern int g1, g2, g3, g4, g5;
extern int _far _pascal P0(void);
extern int _far _pascal P1(int);
extern int _far _pascal P2(int, int);
extern int _far _pascal P3(int, int, int);
extern int _far _pascal P4(int, int, int, int);
extern int _far _pascal P5(int, int, int, int, int);
int _far _pascal f0(int c, int b, int a) { P0(); g1 = c; return 0; }
int _far _pascal f1(int c, int b, int a) { P0(); g1 = b; return 0; }
int _far _pascal f2(int c, int b, int a) { P0(); g1 = c; g2 = b; return 0; }
int _far _pascal f3(int c, int b, int a) { P0(); g1 = a; return 0; }
int _far _pascal f4(int c, int b, int a) { P0(); g1 = c; g2 = a; return 0; }
int _far _pascal f5(int c, int b, int a) { P0(); g1 = b; g2 = a; return 0; }
int _far _pascal f6(int c, int b, int a) { P0(); g1 = c; g2 = b; g3 = a; return 0; }
int _far _pascal f7(int c, int b, int a) { P1(c); g1 = c; return 0; }
int _far _pascal f8(int c, int b, int a) { P1(c); g1 = b; return 0; }
int _far _pascal f9(int c, int b, int a) { P1(c); g1 = c; g2 = b; return 0; }
int _far _pascal f10(int c, int b, int a) { P1(c); g1 = a; return 0; }
int _far _pascal f11(int c, int b, int a) { P1(c); g1 = c; g2 = a; return 0; }
int _far _pascal f12(int c, int b, int a) { P1(c); g1 = b; g2 = a; return 0; }
int _far _pascal f13(int c, int b, int a) { P1(c); g1 = c; g2 = b; g3 = a; return 0; }
int _far _pascal f14(int c, int b, int a) { P2(c, b); g1 = c; return 0; }
int _far _pascal f15(int c, int b, int a) { P2(c, b); g1 = b; return 0; }
int _far _pascal f16(int c, int b, int a) { P2(c, b); g1 = c; g2 = b; return 0; }
int _far _pascal f17(int c, int b, int a) { P2(c, b); g1 = a; return 0; }
int _far _pascal f18(int c, int b, int a) { P2(c, b); g1 = c; g2 = a; return 0; }
int _far _pascal f19(int c, int b, int a) { P2(c, b); g1 = b; g2 = a; return 0; }
int _far _pascal f20(int c, int b, int a) { P2(c, b); g1 = c; g2 = b; g3 = a; return 0; }
int _far _pascal f21(int c, int b, int a) { P3(c, b, a); g1 = c; return 0; }
int _far _pascal f22(int c, int b, int a) { P3(c, b, a); g1 = b; return 0; }
int _far _pascal f23(int c, int b, int a) { P3(c, b, a); g1 = c; g2 = b; return 0; }
int _far _pascal f24(int c, int b, int a) { P3(c, b, a); g1 = a; return 0; }
int _far _pascal f25(int c, int b, int a) { P3(c, b, a); g1 = c; g2 = a; return 0; }
int _far _pascal f26(int c, int b, int a) { P3(c, b, a); g1 = b; g2 = a; return 0; }
int _far _pascal f27(int c, int b, int a) { P3(c, b, a); g1 = c; g2 = b; g3 = a; return 0; }
int _far _pascal f28(int d, int c, int b, int a) { P4(d, c, b, a); g1 = d; return 0; }
int _far _pascal f29(int d, int c, int b, int a) { P4(d, c, b, a); g1 = c; return 0; }
int _far _pascal f30(int d, int c, int b, int a) { P4(d, c, b, a); g1 = d; g2 = c; return 0; }
int _far _pascal f31(int d, int c, int b, int a) { P4(d, c, b, a); g1 = b; return 0; }
int _far _pascal f32(int d, int c, int b, int a) { P4(d, c, b, a); g1 = d; g2 = b; return 0; }
int _far _pascal f33(int d, int c, int b, int a) { P4(d, c, b, a); g1 = c; g2 = b; return 0; }
int _far _pascal f34(int d, int c, int b, int a) { P4(d, c, b, a); g1 = d; g2 = c; g3 = b; return 0; }
int _far _pascal f35(int d, int c, int b, int a) { P4(d, c, b, a); g1 = a; return 0; }
int _far _pascal f36(int d, int c, int b, int a) { P4(d, c, b, a); g1 = d; g2 = a; return 0; }
int _far _pascal f37(int d, int c, int b, int a) { P4(d, c, b, a); g1 = c; g2 = a; return 0; }
int _far _pascal f38(int d, int c, int b, int a) { P4(d, c, b, a); g1 = d; g2 = c; g3 = a; return 0; }
int _far _pascal f39(int d, int c, int b, int a) { P4(d, c, b, a); g1 = b; g2 = a; return 0; }
int _far _pascal f40(int d, int c, int b, int a) { P4(d, c, b, a); g1 = d; g2 = b; g3 = a; return 0; }
int _far _pascal f41(int d, int c, int b, int a) { P4(d, c, b, a); g1 = c; g2 = b; g3 = a; return 0; }
int _far _pascal f42(int d, int c, int b, int a) { P4(d, c, b, a); g1 = d; g2 = c; g3 = b; g4 = a; return 0; }
int _far _pascal f43(int c, int b, int a) { int i; i = P0(); g1 = c; return i; }
int _far _pascal f44(int c, int b, int a) { int i; i = P0(); g1 = b; return i; }
int _far _pascal f45(int c, int b, int a) { int i; i = P0(); g1 = c; g2 = b; return i; }
int _far _pascal f46(int c, int b, int a) { int i; i = P0(); g1 = a; return i; }
int _far _pascal f47(int c, int b, int a) { int i; i = P0(); g1 = c; g2 = a; return i; }
int _far _pascal f48(int c, int b, int a) { int i; i = P0(); g1 = b; g2 = a; return i; }
int _far _pascal f49(int c, int b, int a) { int i; i = P0(); g1 = c; g2 = b; g3 = a; return i; }
int _far _pascal f50(int c, int b, int a) { int i; i = P1(c); g1 = c; return i; }
int _far _pascal f51(int c, int b, int a) { int i; i = P1(c); g1 = b; return i; }
int _far _pascal f52(int c, int b, int a) { int i; i = P1(c); g1 = c; g2 = b; return i; }
int _far _pascal f53(int c, int b, int a) { int i; i = P1(c); g1 = a; return i; }
int _far _pascal f54(int c, int b, int a) { int i; i = P1(c); g1 = c; g2 = a; return i; }
int _far _pascal f55(int c, int b, int a) { int i; i = P1(c); g1 = b; g2 = a; return i; }
int _far _pascal f56(int c, int b, int a) { int i; i = P1(c); g1 = c; g2 = b; g3 = a; return i; }
int _far _pascal f57(int c, int b, int a) { int i; i = P2(c, b); g1 = c; return i; }
int _far _pascal f58(int c, int b, int a) { int i; i = P2(c, b); g1 = b; return i; }
int _far _pascal f59(int c, int b, int a) { int i; i = P2(c, b); g1 = c; g2 = b; return i; }
int _far _pascal f60(int c, int b, int a) { int i; i = P2(c, b); g1 = a; return i; }
int _far _pascal f61(int c, int b, int a) { int i; i = P2(c, b); g1 = c; g2 = a; return i; }
int _far _pascal f62(int c, int b, int a) { int i; i = P2(c, b); g1 = b; g2 = a; return i; }
int _far _pascal f63(int c, int b, int a) { int i; i = P2(c, b); g1 = c; g2 = b; g3 = a; return i; }
int _far _pascal f64(int c, int b, int a) { int i; i = P3(c, b, a); g1 = c; return i; }
int _far _pascal f65(int c, int b, int a) { int i; i = P3(c, b, a); g1 = b; return i; }
int _far _pascal f66(int c, int b, int a) { int i; i = P3(c, b, a); g1 = c; g2 = b; return i; }
int _far _pascal f67(int c, int b, int a) { int i; i = P3(c, b, a); g1 = a; return i; }
int _far _pascal f68(int c, int b, int a) { int i; i = P3(c, b, a); g1 = c; g2 = a; return i; }
int _far _pascal f69(int c, int b, int a) { int i; i = P3(c, b, a); g1 = b; g2 = a; return i; }
int _far _pascal f70(int c, int b, int a) { int i; i = P3(c, b, a); g1 = c; g2 = b; g3 = a; return i; }
int _far _pascal f71(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = d; return i; }
int _far _pascal f72(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = c; return i; }
int _far _pascal f73(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = d; g2 = c; return i; }
int _far _pascal f74(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = b; return i; }
int _far _pascal f75(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = d; g2 = b; return i; }
int _far _pascal f76(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = c; g2 = b; return i; }
int _far _pascal f77(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = d; g2 = c; g3 = b; return i; }
int _far _pascal f78(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = a; return i; }
int _far _pascal f79(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = d; g2 = a; return i; }
int _far _pascal f80(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = c; g2 = a; return i; }
int _far _pascal f81(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = d; g2 = c; g3 = a; return i; }
int _far _pascal f82(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = b; g2 = a; return i; }
int _far _pascal f83(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = d; g2 = b; g3 = a; return i; }
int _far _pascal f84(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = c; g2 = b; g3 = a; return i; }
int _far _pascal f85(int d, int c, int b, int a) { int i; i = P4(d, c, b, a); g1 = d; g2 = c; g3 = b; g4 = a; return i; }
