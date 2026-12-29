/* switches: /AM /G2s /Oxs; /AL /G2s /Oxs; /AC /G3s /Ox; /AS /G2s */
// Virtual calls through a cast to a base, and null pointers to members after a conversion.
extern "C" unsigned results[16];
unsigned results[16];

struct B { int x; B() { x = 1; } virtual int f() { return 1; } int g() { return f() * 10; } };
struct D : B { virtual int f() { return 2; } };
struct E : D { virtual int f() { return 3; } };
struct Holder { D d; E e; };

struct X { int a; };
struct Y { int b; Y() { b = 4; } int g(int k) { return k + b; } };
struct Z : X, Y { int c; };
typedef int (Y::*OfY)(int);
typedef int (Z::*OfZ)(int);
OfZ converted(OfY p) { return p; }

struct Counter { int x; void more() { x++; } };
struct Entry { void (Counter::*what)(); int tag; };

extern "C" void _far start(void) {
    D d;
    E e;
    Holder h;
    D& r = e;
    results[0] = ((B&)d).f();
    results[1] = ((B&)(D&)e).f();
    results[2] = ((B)d).f();
    results[3] = ((B&)h.e).f();
    results[4] = ((B&)r).g();
    results[5] = (*(B*)&h.d).f();

    OfY none = 0, some = &Y::g;
    OfZ a = none, b = some;
    Z z;
    results[6] = a == 0;
    results[7] = a == converted(0);
    results[8] = b == 0;
    results[9] = b == converted(&Y::g);
    results[10] = (z.*b)(3);

    int tag = d.x + 6;
    Entry entry = {&Counter::more, tag};
    Counter counter;
    counter.x = 5;
    (counter.*entry.what)();
    results[11] = counter.x;
    results[12] = entry.tag;
}
extern "C" int _cdecl main() { return 0; }
