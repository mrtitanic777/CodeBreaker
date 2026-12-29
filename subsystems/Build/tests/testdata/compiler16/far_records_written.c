/* switches: /AMw /G2s /Oxs; /AMw /G2sw /Ox; /AMw /G3s /Oxs */
struct R { int a; long d; int b[5]; }; struct O { char t[7]; };
extern struct R gr, ga[]; extern struct O go; extern struct R _far *_far f(struct R _far *);
void a1(struct R _far *p) { struct R r; *(struct R _far *)&r = *p; f(&r); }
void a2(void) { struct R r; *(struct R _far *)&r = gr; f(&r); }
void a3(int i) { struct R r[3]; *(struct R _far *)&r[i] = gr; f(r); }
void a4(int i, struct R _far *p) { struct R r[3]; *(struct R _far *)&r[i] = *p; f(r); }
void a5(struct R _far *p) { *(struct R _far *)&gr = *p; }
void a6(int i, struct R _far *p) { *(struct R _far *)&ga[i] = *p; }
void a7(struct R *q, struct R _far *p) { *(struct R _far *)q = *p; }
void a8(struct R *q) { struct R r; f(&r); *(struct R _far *)q = r; }
void a9(void) { struct R r, s; f(&r); *(struct R _far *)&s = r; f(&s); }
void b1(struct O _far *p) { struct O o; *(struct O _far *)&o = *p; f((struct R _far *)&o); }
void b2(void) { struct R r, s; struct R _far *q = &r; f(&r); s = *q; f(&s); }
void b3(void) { struct R r, s; struct R _far *q = &r; f(&s); *q = s; f(&r); }
