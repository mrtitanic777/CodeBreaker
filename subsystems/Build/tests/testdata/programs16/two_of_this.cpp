/* switches: /AS /G2s /Od; /AS /G2s /Oxs; /AM /G2s /Od */
// Two member functions may differ in nothing but whether they are for near or for far objects.
extern "C" unsigned _cdecl results[48];
unsigned _cdecl results[48];
struct F { int k; int f() _far; int f(); int h() const _far; int h() const; };
int F::f() _far { return 100 + k; }
int F::f() { return 200 + k; }
int F::h() const _far { return 300 + k; }
int F::h() const { return 400 + k; }
struct V { int k; virtual int v() _far; virtual int v(); virtual int w() _far; };
int V::v() _far { return 1; }
int V::v() { return 2; }
int V::w() _far { return 3; }
struct G : V { int v() _far; int w() _far; };
int G::v() _far { return 11; }
int G::w() _far { return 13; }
struct H : V { int v(); int w(); };
int H::v() { return 22; }
int H::w() { return 23; }
int far_v(V _far* p) { return p->v(); }
int near_v(V* p) { return p->v(); }
int near_w(V* p) { return p->w(); }
struct A { int h() _far; int h() const; };
int A::h() _far { return 5; }
int A::h() const { return 6; }
F _far away;
extern "C" void _far _cdecl start(void) {
    F here; here.k = 1; away.k = 2;
    F _far* p = &away; F* q = &here; F _far* r = &here;
    results[0] = p->f(); results[1] = q->f(); results[2] = r->f(); results[3] = p->h(); results[4] = q->h();
    results[5] = away.f(); results[6] = here.f();
    V v; G g; H h;
    results[7] = far_v(&v); results[8] = near_v(&v); results[9] = near_w(&v);
    results[10] = far_v(&g); results[11] = near_v(&g); results[12] = near_w(&g);
    results[13] = far_v(&h); results[14] = near_v(&h); results[15] = near_w(&h); results[16] = h.w();
    results[17] = sizeof(F);
    A a; A _far* b = &a;
    results[18] = a.h(); results[19] = b->h();
}
