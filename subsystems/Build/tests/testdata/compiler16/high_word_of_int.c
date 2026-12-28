/* switches: /AS /G3s /Oxs */
struct S { int a; char b; unsigned char c; long d; struct S *next; };
extern struct S gs[4]; extern unsigned long m0; extern long l0; extern int ga[16];
void a1(int p) { struct S s0; s0.a = 4096; s0.next = &gs[1]; if (p) s0.next->a = 3; m0 = ((long)((int)s0.a * -100) >> 16); s0.next->a = (~s0.next->a); }
void a2(int p) { m0 = ((long)(p * -100) >> 16); }
int a3(int p) { return (int)((long)p >> 16); }
unsigned long a4(int p) { return (long)p >> 16; }
