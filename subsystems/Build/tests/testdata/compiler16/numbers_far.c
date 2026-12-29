/* switches: /AM /G3s /Oxs ; /AM /G3s /Ox ; /AM /G2s /Oxs ; /AM /G2s /Ox */
struct pt { int x; int y; int z; int w; };
struct lp { long a; long b; int c; int d; long e; };
int a, b, c;
long g, h, k;
void a1(struct pt _far *p) { p->x = 5; p->z = 5; }
void a2(struct pt _far *p) { p->x = 5; p->y = 6; }
void a3(struct pt _far *p) { p->x = 5; p->y = 5; a = 5; }
void a4(struct pt _far *p) { a = 5; p->x = 5; p->y = 5; }
void a5(struct pt _far *p, int n) { p->x = n; p->y = n; }
void a6(struct pt _far *p, int n) { p->x = n + 1; p->y = n; }
int a7(struct pt _far *p) { p->x = 5; p->y = 7; return 5; }
void a8(struct lp _far *p) { p->a = -1; p->b = -1; }
void a9(struct lp _far *p) { p->a = 3; p->b = 0; }
void b1(struct lp _far *p) { p->a = 0; p->b = 3; }
void b2(struct pt _far *p) { p->x = a; p->y = 5; }
void b3(struct pt _far *p) { p->x++; p->y = 5; }
void b4(struct pt _far *p, struct pt _far *q) { p->x = 5; p->y = 5; q->x = 5; q->y = 5; }
void b5(struct pt _far *p) { p->x = 5; p->y = 5; p->z = 6; p->w = 6; }
void b6(struct pt _far *p, int i) { p[i].x = 5; p[i].y = 5; }
void b7(long _far *p) { p[0] = 0; p[1] = 0; p[2] = 0; }
void b8(struct pt _far *p) { p->x = -1; p->y = 0; p->z = 0; }
