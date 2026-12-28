/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs */
extern void f(void _far *, int);
extern char g[], *p;
extern int n;
void a1(int i) { char b[40]; f((void _far *)(char _near *)(b + (i - 1)), i); }
void a2(int i) { f((void _far *)(char _near *)(g + i), 0); }
void a3(int i) { f((char _far *)(p + i), 0); }
void a4(int i) { char b[40]; f((char _far *)(b + i), 0); }
void a5(int i) { f((char _far *)(p - i), 0); }
void a6(int i) { char b[40]; f((char _far *)(&b[i + 2]), 0); }
void a7(int i) { f((int _far *)((int _near *)p + i), 0); }
char _far *r1(int i) { return (char _far *)(g + i); }
void a8(int i) { f((char _far *)(n + i), 0); }
void a9(int i) { f((char _far *)((unsigned)p + 4), i); }
void b1(int i) { f((char _far *)(i + p), 0); }
