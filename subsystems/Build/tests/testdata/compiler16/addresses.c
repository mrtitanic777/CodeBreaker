/* switches: /AM /G2sw /Ox */
#define MK_FP(s,o) ((void _far *)(((unsigned long)(unsigned)(s) << 16) | (unsigned)(o)))
extern int g, seg, off; extern int h(int);
int a1(int i, int p) { return i * 2 + p; }
int a2(int i, int p) { return p + i * 2; }
int a3(int i) { return i * 8 + off; }
int a4(int i) { return off + i * 8 + 4; }
int a5(int i, int p, int s) { return *(int _far *)MK_FP(s, i * 2 + p); }
int a6(int i, int p, int s) { return *(int _far *)MK_FP(s, p + i * 2); }
int a7(int i) { return *(int _far *)MK_FP(seg, off + i * 8 + 4); }
void a8(int i) { *(int _far *)MK_FP(seg, i * 8 + off + 6) = 0; }
void a9(int i) { ++*(int _far *)MK_FP(seg, i * 8 + off + 2); }
void b1(int i, int p, int s) { if (*(int _far *)MK_FP(s, i * 2 + p) != 0) g = 1; }
void b2(int i, int p, int s) { if (*(int _far *)MK_FP(s, i * 2 + p) > g) g = 1; }
int b3(int i, int _far *p) { return p[i]; }
int b4(int i, int _far *p) { return p[i + 1] + p[i]; }
int b5(int p, int s) { return *(int _far *)MK_FP(s, p + 2); }
int b6(int p, int s) { return *(int _far *)MK_FP(s, p); }
int b7(long l) { return *(int _far *)MK_FP((int)(l >> 16), (int)l + 6); }
int b8(int _far *p) { return *(int _far *)MK_FP((unsigned)((unsigned long)p >> 16), (unsigned)(unsigned long)p + 6); }
