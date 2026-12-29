/* switches: /AS /G2s /Os; /AS /G2s /Ot; /AS /G2s /Os /Oh; /AM /G2sw /Os /Oh; /AM /G2s /Ox /Oh; /AS /G2s /Od */
/* p->q is read again when a store to something named may have changed it. (With /Oe, which /Ox, /O1 and /O2 have in them, Visual C++ 1.52c does so only
   for the variables of a function. Ours does the same there, but not with /Oh and in the rebuild of a module.) */
unsigned results[20] = { 1 };
struct S { int a; int *q; } s, other;
int x[4], y[4], z[4];
void _far to_a_global(struct S *p) { p->q[0] = 1; s.q = y; p->q[1] = 2; }
void _far beside_it(struct S *p) { p->q[0] = 3; s.a = 5; p->q[1] = 4; }
int _far reads(struct S *p) { int r = p->q[2]; s.q = z; return r * 10 + p->q[2]; }
int _far to_a_variable(void) { struct S t; struct S *p = &t; t.a = 1; t.q = x; p->q[3] = 6; t.q = y; p->q[3] = 7; return p->q[3] + t.a; }
int _far through_another(struct S *p, struct S *r) { p->q[3] += 1; r->q = z; p->q[3] += 20; return p->q[3]; }
void _far start(void) {
    int i;
    s.q = x; to_a_global(&s); s.q = z; beside_it(&s); x[2] = 5; z[2] = 8; s.q = x;
    results[12] = reads(&s); results[13] = to_a_variable(); s.q = x; results[14] = through_another(&s, &s); other.q = y; s.q = x; results[15] = through_another(&other, &s);
    for (i = 0; i < 4; i++) { results[i] = x[i]; results[4 + i] = y[i]; results[8 + i] = z[i]; }
    results[16] = s.a;
}
