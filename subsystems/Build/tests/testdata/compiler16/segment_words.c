/* switches: /AM /G2s /Oxs */
extern int g; extern unsigned h; extern int ei(unsigned); extern int e2(unsigned,unsigned); extern char d[];
#define SEG(x) ((unsigned)((unsigned long)(void _far *)&(x) >> 16))
int a1(void) { return ei(SEG(d)); }
int a2(void) { h = SEG(d); return 0; }
int a3(void) { return SEG(d); }
int a4(void) { return SEG(d) + 5; }
int a5(void) { if (h == SEG(d)) return 1; return 2; }
int a6(void) { char c; return ei(SEG(c)); }
int a7(void) { return e2(SEG(d), SEG(d)); }
int a8(void) { unsigned s = SEG(d); ei(s); return ei(s); }
int a9(char _far *p) { return ei((unsigned)((unsigned long)p >> 16)); }
int b1(char _far *p) { h = (unsigned)((unsigned long)p >> 16); return 0; }
