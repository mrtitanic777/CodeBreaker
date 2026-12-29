/* switches: /AS /G2s; /AM /G2s /Oxs; /AL /G2s /Oxs; /AC /G3s /Ox */
// Virtual functions with `...` called through another base: `this` is moved, the arguments stay where they are.
extern "C" unsigned results[72];
unsigned results[72];
static unsigned at;
static void put(long v) { results[at++] = (unsigned)v; results[at++] = (unsigned)(v >> 16); }
static int sum(const int* p, int n) { int s = 0; while (n--) s = s * 3 + *++p; return s; }

struct R { int a[4]; };
struct A { int a; A() : a(1) {} virtual int f(int n, ...) { return sum(&n, n) + a; } virtual R r(int n, ...); };
struct B { int b; B() : b(2) {} virtual int f(int n, ...) { return sum(&n, n) - b; } virtual R r(int n, ...); };
R A::r(int n, ...) { R x; x.a[0] = n; x.a[1] = a; x.a[2] = x.a[3] = 0; return x; }
R B::r(int n, ...) { R x; x.a[0] = n; x.a[1] = b; x.a[2] = x.a[3] = 0; return x; }

struct C : A, B {
    int c;
    C() : c(300) {}
    int f(int n, ...) { return sum(&n, n) + c + a; }
    R r(int n, ...) { R x; x.a[0] = sum(&n, n); x.a[1] = c; x.a[2] = b; x.a[3] = a; return x; }
};
struct D : virtual A {
    int d;
    D() : d(4000) {}
    int f(int n, ...) { return sum(&n, n) + d + a; }
};
struct E : virtual A, virtual B {
    int e;
    E() : e(5000) {}
    int f(int n, ...) { return sum(&n, n) + e + a * b; }
};
struct F : E, C { int g; F() : g(600) {} int f(int n, ...) { return sum(&n, n) + g + e + c; } };

static void as_a(A* a) { put(a->f(3, 1, 2, 3)); put(a->f(0)); }
static void as_b(B* b) { put(b->f(4, 9, 8, 7, 6)); put(b->f(1, -5)); }

extern "C" void _far start(void)
{
    C c; D d; E e; F f;
    as_a(&c); as_b(&c); as_a(&d); as_a(&e); as_b(&e);
    as_a((C*)&f); as_b((C*)&f); as_a((E*)&f); as_b((E*)&f);
    A* a = &c; B* b = &c;
    R x = a->r(2, 5, 6); put(x.a[0]); put(x.a[1]); put(x.a[3]);
    x = b->r(3, 5, 6, 7); put(x.a[0]); put(x.a[1]); put(x.a[2]);
    B none; as_b(&none);
}
extern "C" int _cdecl main() { return 0; }   // (the library's beginning asks for it; it is not run)
