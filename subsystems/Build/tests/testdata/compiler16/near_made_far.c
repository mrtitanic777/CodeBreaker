/* switches: /AL /G2s /Oxs; /AM /G2sw /Ox; /AC /G2s /Oxs */
struct S { int a; char b; struct S *next; }; extern struct S gs[4]; extern int ga[8]; extern char _far *cp;
extern int h(int _far *); extern int k(struct S _far *, int);
void n1(void) { gs[0].next = &gs[1]; }
int n2(void) { return h(&ga[3]); }
int n3(int i) { return h(&ga[i]); }
int n4(int i) { return k(&gs[2], i); }
int n5(int i) { return h(ga + i + 1); }
void n6(void) { cp = (char _far *)ga + 3; }
void n7(int i) { cp = (char _far *)(ga + i); }
int n8(int i) { int a[4]; a[1] = i; return h(&a[i]); }
