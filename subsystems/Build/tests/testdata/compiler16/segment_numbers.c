/* switches: /AM /G2s /Oxs; /AM /G2sw /Ox */
typedef unsigned short WORD; typedef unsigned long DWORD; typedef unsigned char BYTE;
extern int _far F(void); extern BYTE _far V[]; extern int g; extern int _far G(int, int); extern int _far H(int, int, int, int); extern int _far P1(int); extern int _far PF(void _far *);
#define SEGOF(x) ((WORD)((DWORD)(void _far *)&(x) >> 16))
#define OFFOF(x) ((WORD)(DWORD)(void _far *)&(x))
int a1(void) { return G(5, SEGOF(F)); }
int a2(void) { return G(5, SEGOF(V)); }
int a3(void) { return G(OFFOF(V), SEGOF(V)); }
int a4(void) { return H(5, SEGOF(F), 6, SEGOF(F)); }
int a5(void) { return H(5, SEGOF(V), 6, SEGOF(V)); }
int a6(void) { return P1(SEGOF(F)); }
int a7(void) { int i = SEGOF(F); g = 3; return P1(i); }
void a8(void) { g = SEGOF(F); }
void a9(void) { g = SEGOF(V); }
int b1(int a) { return G(a, SEGOF(F)); }
int b2(int a) { P1(1); return G(P1(a), SEGOF(F)); }
int b3(void) { return SEGOF(F); }
int b4(int a) { return a == SEGOF(F); }
int b5(void) { return G(5, SEGOF(g)); }
int b6(void) { int l; P1(3); return G((int)&l, SEGOF(l)); }
int b7(void) { return PF((void _far *)(((DWORD)SEGOF(F) << 16) | 0x114)); }
int b8(int a) { DWORD d; if (a) d = ((DWORD)SEGOF(F) << 16) | 0x114; else d = 0; return PF((void _far *)d); }
