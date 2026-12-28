/* switches: /AM /G3s /Oxs ; /AM /G2s /Oxs ; /AM /G2s /Ox */
struct lp { long a; long b; int c; int d; long e; };
int a, b;
long g, h, k;
void d3(void) { g = h = 0; }
void d4(void) { g = h = k = 0; }
void d5(void) { g = h = -1; }
void d6(struct lp *p) { p->a = p->b = 0; }
void d7(void) { g = a = 0; }
void d8(void) { a = b = 0; }
long d9(void) { return g = 0; }
void e1(struct lp _far *p) { p->a = p->b = 0; }
void e2(void) { if ((g = 0) == h) a = 1; }
