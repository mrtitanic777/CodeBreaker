/* switches: /AS /G2s; /AM /G2s /Oxs; /AL /G2s /Oxs; /AC /G3s /Ox */
// Classes with a destructor and no constructor, wherever an object of them can stand; and pointers to members in the
// body of the class they are of, which have the form its bases ask for.
extern "C" unsigned results[80];
unsigned results[80];
static unsigned at;
static void put(long v) { results[at++] = (unsigned)v; results[at++] = (unsigned)(v >> 16); }

// Every destructor adds its number behind the ones before it.
static long seen;
static long told() { long was = seen; seen = 0; return was; }
struct D { int n; ~D(); int two() { return n * 2; } };
D::~D() { seen = seen * 10 + n; }
struct S { D d; int k; };
struct T : D { D second; };
struct K { D d; int k; K() : k(1) { d.n = 8; } ~K() { seen = seen * 10 + 9; } };

static char heap[400]; static unsigned used;
void* operator new(unsigned n) { void* p = heap + used; used += (n + 3) & ~3u; return p; }
void operator delete(void*) {}

static void plain() { D a; a.n = 1; D b = { 2 }; }
static void arrays() { D a[2]; a[0].n = 3; a[1].n = 4; D b[2] = { { 5 }, { 6 } }; }
static void inside() { S s; s.d.n = 7; T t; t.n = 8; t.second.n = 1; S l = { { 9 }, 1 }; }
static void copies() { D a; a.n = 1; D b = a; b.n++; D c(b); c.n++; { D e; e.n = 4; } }
static int early(int k) { D a; a.n = 5; if (k) return a.two(); D b; b.n = 6; return b.two(); }
static void rounds() { for (int i = 1; i < 5; i++) { D a; a.n = i; if (i == 2) continue; if (i == 4) break; seen = seen * 10; } }
static void take(D d) { d.n++; }
static D give(int n) { D d; d.n = n; return d; }
static void on_the_heap() { D* p = new D; p->n = 1; delete p; D* q = new D[2]; q[0].n = 2; q[1].n = 3; delete[] q; S* s = new S; s->d.n = 4; delete s; }

struct A { int a; int get() { return a; } }; struct B { int b; int getb() { return b; } };
struct One : A { typedef int (One::*H)(); H now; int One::*d; int own() { return 6; } };
struct Two : A, B { typedef int (Two::*H)(); H now; int Two::*d; int own() { return b * 10; } };
struct Base : virtual A { typedef int (Base::*H)(); H now; int Base::*d; int k; int own() { return a * 100; } };
class User { typedef void (User::*F)(int); F f; public: int n; void hit(int k) { n += k; } User() : f(&User::hit), n(1) {} void go() { (this->*f)(4); } };

extern "C" void _far start(void)
{
    plain(); put(told()); arrays(); put(told()); inside(); put(told()); copies(); put(told());
    put(early(1)); put(told()); put(early(0)); put(told()); rounds(); put(told());
    { D a; a.n = 1; take(a); put(give(5).two()); D g = give(6); put(g.n); } put(told());
    on_the_heap(); put(told()); { K k; } put(told());
    One o; o.a = 3; o.now = &One::own; o.d = &One::a; put(sizeof(One) - sizeof(o.now)); put((o.*o.now)()); put(o.*o.d);
    Two t; t.a = 4; t.b = 5; t.now = &Two::own; t.d = &Two::b; put(sizeof(Two) - sizeof(t.now)); put((t.*t.now)()); put(t.*t.d);
    t.now = (Two::H)&B::getb; put((t.*t.now)()); t.now = (Two::H)&A::get; put((t.*t.now)());
    Base b; b.a = 7; b.k = 8; b.now = &Base::own; b.d = &Base::k; put(sizeof(Base) - sizeof(b.now)); put((b.*b.now)()); put(b.*b.d);
    User u; u.go(); put(u.n);
}
extern "C" int _cdecl main() { return 0; }   // (the library's beginning asks for it; it is not run)
