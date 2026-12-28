/* switches: /AM /G2s /Oxs */
extern int g1, g2; extern int _far _pascal P1(int); extern int _far _pascal P2(int, int); extern int ga[];
int _far _pascal a01(int c, int b) { P1(c); g1 = c + b; return 0; }
int _far _pascal a02(int c, int b) { P1(c); g1 = b + c; return 0; }
int _far _pascal a03(int c, int b) { P1(c); g1 = c - b; return 0; }
int _far _pascal a04(int c, int b) { P1(c); g1 = b - c; return 0; }
int _far _pascal a05(int c, int b) { P1(c); g1 = c + 5; return 0; }
int _far _pascal a06(int c, int b) { P1(c); g1 = c & b; return 0; }
int _far _pascal a07(int c, int b) { P1(c); g1 = c + g2; return 0; }
int _far _pascal a08(int c, int b) { P1(c); g1 = c + b; g2 = c; return 0; }
int _far _pascal a09(int c, int b) { P1(c); return c + b; }
int _far _pascal a10(int c, int b) { P1(c); return b + c; }
int _far _pascal a11(int c, int b) { P1(c); P1(c + b); return 0; }
int _far _pascal a12(int c, int b) { P1(c); P1(b + c); return 0; }
int _far _pascal a13(int c, int b) { P1(c); P1(c + 5); return 0; }
int _far _pascal a14(int c, int b) { P1(c); if (c + b) g1 = 1; return 0; }
int _far _pascal a15(int c, int b) { P1(c); if (c + b > 7) g1 = 1; return 0; }
int _far _pascal a16(int c, int b) { P1(c); g1 = ga[c]; return 0; }
int _far _pascal a17(int c, int b) { P1(c); g1 = c * 2; return 0; }
int _far _pascal a18(int c, int b) { P1(c); g1 = -c; return 0; }
int _far _pascal a19(int c, int b) { P1(c); g1 = ~c; return 0; }
int _far _pascal a20(int c, int b) { P1(c); g1 = c << 3; return 0; }
int _far _pascal a21(int c, int b) { P1(c); g1 = c >> 3; return 0; }
int _far _pascal a22(int c, int b) { P1(c); g1 = c + b + g2; return 0; }
int _far _pascal a23(int c, int b) { P2(c, b); g1 = c + b; return 0; }
int _far _pascal a24(int c, int b) { P2(c, b); g1 = b + c; return 0; }
int _far _pascal a25(int c, int b) { P2(c, b); g1 = c + b; g2 = b; return 0; }
int _far _pascal a26(int c, int b) { P2(c, b); g1 = c + b; g2 = c; return 0; }
int _far _pascal a27(int c, int b) { P2(c, b); g1 = c - b; return 0; }
int _far _pascal a28(int c, int b) { P2(c, b); return c + b; }
int _far _pascal a29(int c, int b) { P2(c, b); P1(c + b); return 0; }
int _far _pascal a30(int c, int b) { P1(c); g1 = b * 2 + c; return 0; }
int _far _pascal a31(int c, int b) { P1(c); if (g1) g1 = c + b; return 0; }
int _far _pascal a32(int c, int b) { P1(c); g1 = (c + b) * 3; return 0; }
int _far _pascal a33(int c, int b) { P1(c); g1 = c | 7; return 0; }
int _far _pascal a34(int c, int b) { P1(c); g1 = c - 1; return 0; }
int _far _pascal a35(int c, int b) { P1(c); g1 = (c + b) & 7; return 0; }
int _far _pascal a36(int c, int b) { P1(c); ga[c + b] = 1; return 0; }
int _far _pascal a37(int c, int b) { P1(c); g1 = g2 - c; return 0; }
int _far _pascal a38(int c, int b) { P1(c); g1 += c + b; return 0; }
int _far _pascal a39(int c, int b) { int i = P1(b); P1(1); g1 = i + c; return 0; }
