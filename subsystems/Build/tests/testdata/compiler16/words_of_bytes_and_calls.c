/* switches: /AM /G2s /Oxs */
typedef unsigned char u1; typedef unsigned u2;
#define CONCAT11(h, l) ((u2)(((u2)(u1)(h) << 8) | (u1)(l)))
extern int g, k; extern char c; extern u1 uc, ud; extern int e1(int); extern char ec(void); extern int e2(int, int); extern u1 _far fc;
int a1(int a) { return CONCAT11(uc, a); }
int a2(int a) { return (a & 0xFF) | (uc << 8); }
int a3(int a, int b) { return (a & 0xFF) | (b << 8); }
int a4(int a, int b) { return (a & 0xFF) | (b & 0xFF00); }
int a5(int a, int b) { return (b & 0xFF00) | (a & 0xFF); }
int a6(int a, int b) { return (g & 0xFF) | (k << 8); }
int a7(int a) { u1 v = a; return CONCAT11(v, v); }
int a8(int a) { char v[4]; e1((int)v); return CONCAT11(v[1], v[0]); }
int a9(int a) { return CONCAT11(uc, e1(5)); }
int b1(int a) { return CONCAT11(e1(5), uc); }
int b2(int a) { return CONCAT11(e1(5), 7); }
int b3(int a) { return CONCAT11(7, e1(5)); }
int b4(int a) { return CONCAT11(e1(a), e1(5)); }
int b5(int a) { return CONCAT11(fc, a); }
int b6(int a) { return CONCAT11(a, fc); }
int b7(int a) { return CONCAT11(0x59, 0) + a; }
int b8(int a) { return CONCAT11(a + 1, uc); }
int b9(int a) { return CONCAT11(uc, a + 1); }
int c1(int a, int b) { return CONCAT11(a - 1, b + 1); }
int c2(int a, int b) { return CONCAT11(a, b) | 0x8000; }
int c3(int a, int b) { return e2(CONCAT11(a, 3), b); }
long c4(int a, int b) { return ((long)CONCAT11(a, b) << 16) | CONCAT11(1, 2); }
int c5(int a) { g = CONCAT11(uc, a); return a; }
int c6(int a) { return e1(CONCAT11(a, a)); }
