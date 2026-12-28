/* switches: /AM /G2s /Oxs */
extern int g1, g2, g3, g4; extern int _far _pascal P1(int); extern int _far _pascal P2(int, int); extern int _far _pascal P3(int, int, int); extern int _far _pascal P4(int, int, int, int); extern int _far _pascal P5(int, int, int, int, int);
extern int _far _pascal PL(long, int); extern int _far _pascal PC(char, int, int); extern int _far _pascal PF(int _far *, int); extern int _far _pascal PP(int *, int, int);
int _far _pascal t01(int d, int c, int b, int a) { P3(d, c, b); g1 = a; g2 = d; return 0; }
int _far _pascal t02(int d, int c, int b, int a) { P3(c, b, a); g1 = d; P1(d); g2 = d; return 0; }
int _far _pascal t03(int d, int c, int b, int a) { P1(d); P3(c, b, a); g1 = c; return 0; }
int _far _pascal t04(int d, int c, int b, int a) { P3(d, c, b); P1(a); g1 = d; return 0; }
int _far _pascal t05(int e, int d, int c, int b, int a) { P5(e, d, c, b, a); g1 = e; return 0; }
int _far _pascal t06(int e, int d, int c, int b, int a) { P5(e, d, c, b, a); g1 = a; g2 = b; g3 = c; return 0; }
int _far _pascal t07(int c, int b, int a) { P3(c, b, a); g1 = b; g2 = b; g3 = c; return 0; }
int _far _pascal t08(int c, int b, int a) { int i; i = P2(c, b); g1 = i; g2 = c; return 0; }
int _far _pascal t09(int c, int b, int a) { int i; i = P2(c, b); g1 = c; g2 = i; return 0; }
int _far _pascal t10(int c, int b, int a) { int i; i = P2(c, b); g1 = c; g2 = i; g3 = i; return 0; }
int _far _pascal t11(int c, int b, int a) { int i; i = P1(c); g1 = i; g2 = c; return i; }
int _far _pascal t12(int c, int b, int a) { int i; i = P3(c, b, a); g1 = i; g2 = c; return 0; }
int _far _pascal t13(int c, int b, int a) { int i; i = P2(c, b); P1(1); g1 = c; return i; }
int _far _pascal t14(int c, int b, int a) { int i; i = P3(c, b, a); P1(1); g1 = c; g2 = b; return i; }
int _far _pascal t15(int c, int b, int a) { int i; i = P2(c, b); P2(c, i); return 0; }
int _far _pascal t16(int c, int b, int a) { int i; i = P2(c, b); if (i) g1 = c; return 0; }
int _far _pascal t17(int c, int b, int a) { int i; i = P2(c, b); g1 = c; if (i) g1 = 1; return 0; }
int _far _pascal t18(int c, int b, int a) { if (P3(c, b, a)) g1 = c; return 0; }
int _far _pascal t19(int c, int b, int a) { P3(c, b, a); g1 = c; if (g2) g1 = c; return 0; }
int _far _pascal t20(int c, int b, int a) { P3(c, b, a); g1 = c; if (g2) P1(c); return 0; }
int _far _pascal t21(int c, int b, int a) { P3(c, b, a); if (g2) P1(c); return c; }
int _far _pascal t22(long l, int b) { PL(l, b); g1 = b; return 0; }
int _far _pascal t23(char x, int b, int a) { PC(x, b, a); g1 = b; return 0; }
int _far _pascal t24(int _far *p, int b) { PF(p, b); g1 = b; return 0; }
int _far _pascal t25(int *p, int b, int a) { PP(p, b, a); g1 = *p; return 0; }
int _far _pascal t26(int *p, int b, int a) { PP(p, b, a); *p = 0; return 0; }
int _far _pascal t27(int *p, int b, int a) { PP(p, b, a); g1 = *p; g2 = p[1]; return 0; }
int _far _pascal t28(int c, int b, int a) { P3(c, b, a); g1 = c; P3(c, b, a); g2 = b; return a; }
int _far _pascal t29(int c, int b, int a) { P2(c, b); g1 = c + a; return b; }
int _far _pascal t30(int c, int b, int a) { P3(c, b, a); return a; }
int _far _pascal t31(int c, int b, int a) { a = P2(c, b); g1 = c; return a; }
int _far _pascal t32(int c, int b, int a) { a = 5; P3(c, b, a); g1 = c; return 0; }
int _far _pascal t33(int d, int c, int b, int a) { P2(d, c); P2(b, a); g1 = d; g2 = c; g3 = b; return a; }
int _far _pascal t34(int d, int c, int b, int a) { g1 = d; P2(c, b); g2 = c; g3 = b; return a; }
int _far _pascal t35(int c, int b, int a) { int j; P3(c, b, a); j = P1(1); P1(2); g1 = c; return j; }
int _far _pascal t36(int c, int b, int a) { P1(P2(c, b)); g1 = c; return 0; }
int _far _pascal t37(int c, int b, int a) { P2(P1(c), b); g1 = c; return 0; }
int _far _pascal t38(int c, int b, int a) { P3(P1(c), b, a); g1 = c; return 0; }
