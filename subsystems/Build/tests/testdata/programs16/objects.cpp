/* switches: /AS /G2s; /AM /G2s /Oxs; /AL /G2s /Oxs; /AC /G3s /Ox */
// Classes: virtual bases, tables of functions, pointers to members, operators, arrays of objects and what is made and let go for a moment.
extern "C" unsigned results[72];
unsigned results[72];
static unsigned at;
static void put(long v) { results[at++] = (unsigned)v; results[at++] = (unsigned)(v >> 16); }
static char heap[3000];
static unsigned used;
void* operator new(unsigned n) { void* p = heap + used; used += (n + 1) & ~1; return p; }
static int freed;
void operator delete(void* p) { if (p) freed++; }
static long trace;
static void step(int k) { trace = trace * 7 + k; }

struct V {
    int v;
    V(int k = 1) : v(k) { step(1); }
    V(const V& o) : v(o.v + 1) { step(2); }
    virtual int f() { return v; }
    virtual ~V() { step(3); }
};
struct A : virtual V {
    int a;
    A(int k) : V(k), a(k * 2) { step(4); }
    int f() { return a * 10 + v; }
    virtual long two(int k, long l) { return a + k * l; }
    ~A() { step(5); }
};
struct B : virtual V {
    int b;
    B(int k) : b(k + 100) { count++; }
    virtual int g(int k) { return b - k; }
    ~B() { count--; }
    static int count;
};
int B::count = 0;
struct C : A, B {
    int c;
    C(int k) : V(k + 50), A(k), B(k), c(k) {}
    C(const C& o) : V(o), A(o), B(o), c(o.c + 1000) {}
    int f() { return c + a; }
    int g(int k) { return B::g(k) * 2 + c; }
    long two(int k, long l) { return A::two(l, k) + c; }
    int h(int k) const { return c * k + v; }
    ~C() { step(6); }
};
struct S { int a[5]; };
S sum(const S& x, S y) { for (int i = 0; i < 5; i++) y.a[i] += x.a[i]; return y; }
C give(int k) { return C(k); }
int take(V v, S s, C c) { return v.v + s.a[4] + c.f(); }

struct Num {
    long n;
    Num(long k = 0) : n(k) {}
    Num operator+(const Num& o) const { return Num(n + o.n); }
    Num& operator+=(const Num& o) { n += o.n; return *this; }
    operator long() const { return n; }
    Num operator++(int) { Num was = *this; n++; return was; }
    int operator[](int k) { return (int)n + k; }
};
struct Plain { int p; int q; int one(int k) { return p + k; } int two(int k) { return q * k; } };
struct Pm : Plain, C {
    int m;
    Pm() : C(9), m(11) { p = 12; q = 5; }
    int own(int k) { return m - k; }
    virtual int late(int k) { return m * k; }
    int many(int n, ...) { int* p = &n; int s = m; while (n--) s += *++p; return s; }
};
struct Part { int id; static int next; Part() : id(next++) {} ~Part() { step(id); next--; } };
int Part::next = 1;
struct Arrays { Part all[3]; Part last; };
int inline twice(int k) { static int n = 5; return n += k; }
int& ref(int k) { static int all[4]; return all[k]; }
int over(int) { return 1; }
int over(long) { return 2; }
int over(const char*) { return 3; }
int over(char) { return 4; }
int over(V&) { return 5; }

static void bases(void)
{
    C c(3); V* v = &c; A* a = &c; B* b = &c;
    put(v->f()); put(a->V::f()); put(b->g(5)); put(a->two(6, 70000L)); put(B::count); put(b->f());
}
static void values(void)
{
    S x, y;
    for (int i = 0; i < 5; i++) { x.a[i] = i; y.a[i] = i * 10; }
    S z = sum(x, y); put(z.a[3]);
    C c = give(7); put(c.c); put(take(V(5), z, c));
    C d(c); d = c; put(d.c); put(d.v);
}
static void numbers(void)
{
    Num n = Num(5) + Num(70000L);
    n += 3; put(n++); put(n); put(n[2]);
}
static void members(void)
{
    // (not as a pointer to a member of Pm: Visual C++ 1.52c leaves a word of that unset)
    int (Plain::*second)(int) = &Plain::two;
    int (Pm::*third)(int) = 0;
    Pm m; int (Pm::*p)(int) = &Pm::own; put((m.*p)(4)); p = &Pm::late; put((m.*p)(4));
    put((m.*second)(4));
    third = &Pm::g; put((m.*third)(4));
    int Pm::*d = &Pm::m; put(m.*d);
    d = 0; put(d == 0); put(m.many(3, 4, 5, 6));
}
extern "C" void _far start(void)
{
    bases(); put(trace); trace = 0;
    values(); put(trace); trace = 0;
    numbers(); members(); trace = 0;
    { Arrays a; } put(trace); put(Part::next); trace = 0;
    Part* p = new Part[4]; put(p[3].id); delete[] p; put(trace); put(freed);
    V* v = new C(4); delete v; put(freed);
    V* none = 0; delete none;
    put(twice(1) * 100L); put(twice(2)); ref(2) = 4; ref(2)++; put(ref(2));
    V w; put(over(1) + over(1L) * 10 + over("x") * 100 + over('c') * 1000 + over(w) * 10000L);
}
extern "C" int _cdecl main() { return 0; }   // (the library's beginning asks for it; it is not run)
