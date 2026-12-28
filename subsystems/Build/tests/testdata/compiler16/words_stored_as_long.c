/* switches: /AM /G2sw /Oxs; /AS /G2s /Oxs */
typedef unsigned u2; typedef unsigned long u4;
#define CONCAT22(h, l) (((u4)(u2)(h) << 16) | (u2)(l))
extern int g; extern u4 gl; extern int e1(int); extern int e0(void);
int a1(char _far *p) { while (*p) { if (!e1(*p)) break; p = (char _far *)CONCAT22((u4)p >> 16, (int)p + 1); } return 0; }
long a2(int a, int h) { *(u4 *)&a = CONCAT22(h, a + 1); e1(a); e1(h); return *(long *)&a; }
int a3(int h, int l) { e1(h); gl = CONCAT22(h, l); return h; }
int a4(int h, int l) { e1(h); gl = CONCAT22(h, l + 1); return h; }
int a5(int h, int l) { e1(l); gl = CONCAT22(h, l); return l; }
int a6(int h, u4 *p) { e1(h); *p = CONCAT22(h, 5); return h; }
int a7(int h, u4 _far *p) { e1(h); *p = CONCAT22(h, g); return h; }
int a8(int h) { u4 v[3]; e1(h); v[1] = CONCAT22(h, e0()); e1((int)v); return h; }
int a9(int h, int l) { gl = CONCAT22(h, l); return h; }
int b1(int h, int l) { e1(h); gl = CONCAT22(h, l); return l; }
int b2(int h, int l) { e1(h); gl = CONCAT22(h, 0); return h; }
int b3(int h, int l) { e1(h); gl = CONCAT22(0, h); return h; }
int b4(int h, int l) { e1(h); gl += CONCAT22(h, l); return h; }
int b5(int h, int l) { e1(h); e1(l); gl = CONCAT22(h, l); e1(l); return h; }
int b6(int h, int l) { e1(h); gl = (long)h; return h; }
int b7(int h, int l) { e1(h); gl = (u2)h; return h; }
