/* switches: /AS /G2s /Ox; /AM /G2s /Oxs; /AL /G3s /Oxs; /AC /G2s /Ox; /AM /G2s /Oxsb2; /AL /G2s /Oxb2; /AS /G2s /Oxb0 */
/* Members, constructors and destructors put in the place of their calls. */
extern "C" unsigned results[160];
unsigned results[160];
static int n;
static void put(unsigned v) { results[n++] = v; }
void operator delete(void *) {}
int alive;
struct Object {
    int v;
    Object(int a) : v(a) { ++alive; put(v); }
    Object(const Object &o) : v(o.v + 100) { ++alive; put(v); }
    ~Object() { --alive; put(0x1000 + v); }
    int get() const { return v; }
    Object &add(int a) { v += a; return *this; }
    int &ref() { return v; }
    Object &operator=(const Object &o) { v = o.v; put(0x2000 + v); return *this; }
    static int all() { return alive; }
    int outside(int a);
};
inline int Object::outside(int a) { for (int i = 0; i < a; i++) v += i; return v; }
inline Object operator+(const Object &a, const Object &b) { return Object(a.v + b.v); }
inline void swap(int &a, int &b) { int t = a; a = b; b = t; }
inline int with_object(int a) { Object o(a); if (a & 1) return o.get(); return o.v * 2; }
struct Base { int b; Base(int a) : b(a) {} virtual ~Base() { put(0x3000 + b); } virtual int f() { return b; } int g() { return f() + 1; } };
struct Two { int t; Two() : t(9) {} int h() { return t; } };
struct Derived : Two, Base { Object o; Derived(int a) : Base(a), o(a + 1) {} ~Derived() { put(0x4000); } int f() { return Base::f() * 10 + h(); } };
struct Virtual : virtual Two { Object x; Virtual() : x(50) {} int w() { return t + x.v; } };
struct List { int d[8]; int n; List() : n(0) {} void push(int a) { if (n < 8) d[n++] = a; } int &operator[](int i) { return d[i]; } int size() const { return n; } int empty() const { return n == 0; } };
int by_reference(Base &p) { return p.f() + p.g(); }
int choice(int a) { return a > 2 && with_object(a) > 3 ? with_object(a + 2) : with_object(1) || with_object(2); }
extern "C" void _far start(void)
{
    int a = 1, b = 2; swap(a, b); put(a); put(b);
    { Object x(5); Object y = x + Object(6); x = y + x; put(x.add(3).get()); x.ref() = 3; put(x.v); put(Object::all()); put(y.outside(4)); }
    for (int i = 0; i < 5; i++) put(choice(i));
    { Derived d(4); put(by_reference(d)); put(d.h()); Base q(d); put(by_reference(q)); }
    { Virtual v; put(v.w()); }
    List l; while (l.size() < 8) l.push(l.empty() ? 1 : l[l.size() - 1] * 2);
    l[2] = l[3] = l.size(); for (int k = 0; k < l.size(); k++) put(l[k]);
    int c = 0; while (c < 3 && Object(c).get() != 2) c++; put(c); put(alive);
}
extern "C" int _cdecl main() { return 0; }   // (the library's beginning asks for it; it is not run)
