/* switches: /AS /G2s /Od; /AS /G2s /Oxs; /AM /G2s /Od; /AM /G3s /Ox */
// Objects outside of DGROUP with functions for far ones: `this` keeps its segment on every way into a function.
extern "C" unsigned _cdecl results[48];
unsigned _cdecl results[48];
int at = 0, made = 0, gone = 0, given = 0, back = 0;
void put(unsigned n) { results[at++] = n; }
int _far memory[100];
void _far* operator new(unsigned size) { given = size; return memory; }
void operator delete(void _far* p) { back = p == (void _far*)memory; }
void operator delete(void _huge*) { back = -1; } // (the helper functions of 1.52c name it)

struct A { int a; int first() _far; };
struct B { int b; B() _far; int second() _far; virtual int v() _far; };
struct C : A, B { int c; C() _far; ~C() _far; int own() _far; int v() _far; };
int A::first() _far { return a; }
int B::second() _far { return b; }
int B::v() _far { return 1000 + b; }
B::B() _far { b = 0; }
C::C() _far { a = 10 + made; b = 20 + made; c = 30 + made; made++; }
C::~C() _far { gone = gone * 10 + c - 30; }
int C::own() _far { return c; }
int C::v() _far { return 2000 + c; }
struct V { int k; V() _far; virtual ~V() _far; };
struct W : V { int m; W() _far; ~W() _far; };
V::V() _far { k = 7; }
V::~V() _far { gone += k; }
W::W() _far { m = 70; }
W::~W() _far { gone += m; }

int _far space[40];
int through(C _far* p, int (C::*f)() _far) { return (p->*f)(); }
int by_base(B _far* p) { return p->v() + p->second(); }

void several() {
    int i;
    C _far* p = new _far C[3];
    put(given); put(made);
    for (i = 0; i < 3; i++) { put(p[i].first()); put(p[i].second()); put(p[i].own()); put(p[i].v()); }
    put(by_base(p + 1)); put(p[2].A::first()); put((*(p + 1)).B::v());
    put(through(p + 2, &C::own));
    delete[] p; put(gone); put(back); gone = back = 0;
}
void single() {
    C _far* p = new _far C; put(given); put(p->own()); put(p->second());
    delete p; put(gone); put(back); gone = back = 0;
    V _far* v = new _far W; put(given); put(v->k); delete v; put(gone); put(back); gone = 0;
}
void not_new() {
    C near_one; put(near_one.second()); put(near_one.v()); put(by_base(&near_one));
    space[3] = 5; A _far* a = (A _far*)(space + 3); put(a->first());
}
extern "C" void _far _cdecl start(void) { several(); single(); not_new(); }
