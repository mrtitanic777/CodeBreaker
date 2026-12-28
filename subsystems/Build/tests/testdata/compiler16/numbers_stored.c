/* switches: /AM /G3s /Oxs ; /AM /G3s /Ox ; /AM /G2s /Oxs */
struct pt { int x; int y; int z; int w; };
struct lp { long a; long b; int c; };
int a, b, c;
long g, h;
int arr[8];
extern struct pt gp;
void f1(struct pt _far *p) { p->x = 0; p->y = 0; }
void f2(struct pt _far *p) { p->x = 5; p->y = 5; }
void f3(struct pt _far *p) { p->x = -1; p->y = -1; }
void f4(struct pt *p) { p->x = 0; p->y = 0; }
void f5(struct pt *p) { p->x = 5; p->y = 5; }
void f6(struct pt *p) { p->x = 0; p->y = 0; p->z = 0; }
void f7(struct pt *p) { p->x = 0; p->y = 0; p->z = 0; p->w = 0; }
void f8(void) { gp.x = 0; gp.y = 0; }
void f9(void) { gp.x = 7; gp.y = 7; }
void g1(void) { arr[0] = 0; arr[1] = 0; }
void g2(void) { arr[0] = 300; arr[1] = 300; arr[2] = 300; }
void g3(struct lp _far *p) { p->a = 0; }
void g4(struct lp _far *p) { p->a = 0; p->b = 0; }
void g5(struct lp _far *p) { p->a = -1; p->c = -1; }
void g6(struct lp *p) { p->a = 0; p->c = 0; }
void g7(struct lp *p) { p->a = 0x50005; }
void g8(void) { g = 0; h = 0; }
void g9(void) { g = 0; a = 0; }
void h1(void) { g = -1; }
void h2(struct pt *p) { p->y = 0; p->x = 0; }
void h3(struct pt _far *p) { p->x = 0; p->y = 0; p->z = 3; }
int h4(struct pt _far *p) { p->x = 0; p->y = 0; return 0; }
void h5(struct pt _far *p) { p->x = 0; p->z = 0; }
void h6(void) { gp.x = 0; gp.y = 0; gp.z = 0; gp.w = 0; }
void h7(void) { int t[2]; t[0] = 0; t[1] = 0; f4((struct pt *)t); }
void k1(struct pt *p) { p->y = 5; p->x = 5; }
void k2(void) { gp.y = 0; gp.x = 0; }
void k3(void) { gp.y = 7; gp.x = 7; }
void k4(struct pt _far *p) { p->y = 0; p->x = 0; }
void k5(struct pt *p) { p->w = 0; p->z = 0; p->y = 0; p->x = 0; }
void k6(struct pt *p) { p->y = 0; p->x = 0; a = 0; }
int k7(struct pt *p) { p->y = 0; p->x = 0; return 0; }
void k8(struct pt *p) { a = 0; p->y = 0; p->x = 0; }
void k9(struct pt *p) { p->y = 0; p->x = 0; p->z = 0; }
void m1(struct pt *p, int n) { p->y = n; p->x = n; }
void m2(struct pt *p, int n) { p->x = n; p->y = n; }
void m3(struct pt *p) { p->y = 6; p->x = 5; }
void n1(struct pt *p) { p->y = 5; p->x = 5; p->z = 5; }
int n2(struct pt *p) { p->y = 5; p->x = 5; return 5; }
void n3(struct pt *p) { p->w = 5; p->z = 5; p->y = 5; p->x = 5; }
void n4(struct pt *p) { p->y = -1; p->x = -1; p->z = -1; }
void n5(struct pt *p) { p->x = 5; p->w = 5; p->z = 5; }
void n6(struct pt *p) { p->x = 0; p->w = 0; p->z = 0; }
void n7(void) { h = 0; g = 0; k5((struct pt *)arr); }
void n8(struct lp *p) { p->b = 0; }
void n9(int i) { ((long *)arr)[i] = 0; }
void o1(struct lp *p) { p->a = 0; p->b = 0; }
void o2(struct lp *p) { p->a = -1; p->b = -1; }
void o3(void) { long x[2]; x[0] = 0; x[1] = 0; f4((struct pt *)x); }
int o4(struct lp *p) { p->a = 0; return 0; }
long o5(struct lp *p) { p->a = 0; return 0; }
long o6(struct lp *p) { return p->a = 0; }
