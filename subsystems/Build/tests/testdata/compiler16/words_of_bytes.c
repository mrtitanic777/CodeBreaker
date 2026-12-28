/* switches: /AM /G2s /Oxs */
typedef unsigned char u1; typedef unsigned u2;
#define CONCAT11(h, l) ((u2)(((u2)(u1)(h) << 8) | (u1)(l)))
extern int g; extern char c; extern u1 uc, ud; extern int e1(int); extern char ec(void); extern int e2(int, int);
int a1(u1 a, u1 b) { return CONCAT11(a, b); }
int a2(int a, int b) { return CONCAT11(a, b); }
int a3(int a) { return CONCAT11(a, 5); }
int a4(int a) { return CONCAT11(5, a); }
int a5(void) { return CONCAT11(uc, ud); }
int a6(void) { return CONCAT11(uc, 0); }
int a7(void) { return CONCAT11(0, uc); }
int a8(int a) { return e1(CONCAT11(a, uc)); }
int a9(int a) { return CONCAT11(e1(5), a); }
int b1(int a) { return CONCAT11(a, e1(5)); }
int b2(int a) { return CONCAT11(a >> 8, a); }
int b3(int a) { return CONCAT11(a, a >> 8); }
int b4(int a, int b) { return CONCAT11(a >> 8, b); }
int b5(int a, int b) { g = CONCAT11(a, b); return 0; }
int b6(int a, int b) { return e2(CONCAT11(a, b), CONCAT11(b, a)); }
int b7(u1 *p) { return CONCAT11(p[1], p[0]); }
int b8(u1 *p) { return CONCAT11(p[0], p[1]); }
int b9(int a) { return CONCAT11(3, a) + 1; }
int c1(int a) { return CONCAT11(a, ec()); }
int c2(int a) { return (a & 0xFF00) | uc; }
int c3(int a) { return (a & 0xFF) | (uc << 8); }
int c4(u1 a, u1 b) { return (a << 8) + b; }
int c5(u1 a, u1 b) { return b | (a << 8); }
int c6(u1 a, u1 b) { return a * 256 + b; }
int c7(int a) { return CONCAT11(4, a + 3); }
int c8(int a) { return CONCAT11(a + 3, 4); }
int c9(int a, int b) { if (CONCAT11(a, b) == 5) return 1; return 2; }
