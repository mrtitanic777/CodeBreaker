/* switches: /AM /G3s /Oxs ; /AM /G3s /Ox ; /AM /G2s /Oxs ; /AM /G2s /Ox */
struct pt { int x; int y; int z; int w; };
struct lp { long a; long b; int c; int d; long e; };
int a, b, c;
long g, h, k;
extern void far0(void);
extern void far1(int);
extern void far2(long);
void a1(struct lp *p) { p->a = -1; p->b = -1; p->c = -1; }
void a2(struct lp *p) { p->c = -1; p->a = -1; }
void a3(struct lp *p) { p->c = -1; p->d = -1; p->a = -1; }
void a4(struct lp *p) { p->a = 0x50006; p->b = 0x50006; }
void a5(struct lp *p) { p->a = 6; p->b = 6; }
void a6(struct lp *p) { p->a = 1; }
void a7(struct lp *p) { p->a = 6; p->c = 6; }
void a8(struct lp *p) { p->a = 6; p->c = 0; }
void a9(struct lp *p) { p->a = 1; p->b = 2; }
void b1(struct lp *p, struct lp *q) { p->a = 0; q->a = 0; }
void b2(struct lp *p, struct lp *q) { p->a = -1; q->a = -1; }
void b3(struct lp _far *p, struct lp _far *q) { p->a = 0; q->a = 0; }
void b4(struct pt *p, struct pt *q) { p->y = 0; p->x = 0; q->y = 0; q->x = 0; }
void b5(void) { g = 0; far0(); h = 0; }
void b6(void) { g = 0; far1(0); }
void b7(void) { g = 0; far2(0); }
void b8(void) { g = -1; h = -1; k = -1; }
void b9(void) { g = -1; far2(-1); }
void c1(int n) { if (n) g = 0; h = 0; }
void c2(int n) { g = 0; if (n) h = 0; }
void c3(void) { g = 0; a = 0; h = 0; }
void c4(void) { a = 0; g = 0; }
void c5(void) { a = 0; g = 0; b = 0; }
void c6(void) { a = 7; g = 7; }
void c7(void) { g = 7; h = 7; }
void c8(void) { g = 0x70007; h = 0x70007; a = 7; }
void c9(void) { g = 0; a = b; h = 0; }
void d1(void) { g = 0; a = b + c; h = 0; }
void d2(struct lp *p, int i) { p[i].a = 0; }
void d3(struct lp _far *p, int i) { p[i].b = 0; }
void d4(struct pt *p, int n) { p->y = 0; p->x = 0; a = n; }
long d5(struct lp *p) { p->a = 0; return p->b; }
void d6(long *p) { *p++ = 0; *p++ = 0; g = (long)p; }
void d7(void) { long x = 0; far1((int)&x); }
void d8(void) { static long x; x = 0; far1((int)&x); }
void d9(void) { g = -1; a = -1; b = -1; }
