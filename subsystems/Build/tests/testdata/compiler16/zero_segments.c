/* switches: /AM /G2s /Ox */
extern int g; extern int e1(int); extern int _near n1(int); extern int e2(int,int); extern int _far _pascal p1(int); extern int ei(unsigned); extern char d[];
#define SEG(x) ((unsigned)((unsigned long)(void _far *)&(x) >> 16))
int a1(void) { return e1(0); }
int a2(void) { return e1((int)((unsigned)0 >> 1)); }
int a3(void) { return ei((unsigned)((unsigned long)(void _far *)0 >> 16)); }
int a4(void) { return ei(SEG(d)); }
int a5(void) { return ei((unsigned)((unsigned long)5 >> 16)); }
int a6(int a) { return ei((unsigned)((unsigned long)(unsigned)a >> 16)); }
int a7(int a) { return ei(a & 0); }
int a8(int a) { return ei(a * 0); }
int a9(void) { int v = 0; return ei(v); }
int b1(void) { int v; v = 0; e1(v); return ei(v); }
