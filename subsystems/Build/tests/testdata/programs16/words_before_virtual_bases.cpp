/* switches: /AL /G2s /Oxs; /AM /G2s /Oxs; /AS /G0s /Os; /AL /G2s /Od; /AS /G2s /Ox /vd1; /AC /G3s /Ox */
// #pragma vtordisp: virtual bases with and without the word before them that says how far they have moved.
extern "C" unsigned _cdecl results[32];
unsigned _cdecl results[32];
int at = 0;
void put(int n) { results[at++] = n; }

struct V { int v; V() { v = 0; } virtual int f() { return 1; } };
struct A : virtual V { int a; A() { a = f(); } int f() { return 2; } };
#pragma vtordisp(off)
struct B : virtual V { int a; B() { a = f(); } int f() { return 3; } };
struct DA : A { int z; DA() { z = f(); } int f() { return 5; } };
struct DB : B { int z; DB() { z = f(); } int f() { return 6; } };
#pragma vtordisp(on)
struct C : virtual V { int a; C() { a = f(); } int f() { return a + 7; } };
#pragma vtordisp()
struct D : virtual V { int a; D() { a = f(); } int f() { return 8; } };

void bases() {
    A a; B b; D d; DA da; DB db; V* p;
    int size = sizeof(V*);
    put(sizeof(A) - size); put(sizeof(B) - size); put(sizeof(C) - size); put(sizeof(D) - size); put(sizeof(DA) - size); put(sizeof(DB) - size);
    put(a.a); put(b.a); put(d.a); put(da.A::a); put(da.z); put(db.B::a); put(db.z);
    p = &da; put(p->f()); p = &db; put(p->f()); p = &a; put(p->f()); p = &b; put(p->f()); p = &d; put(p->f());
}

extern "C" void _far _cdecl start(void) { bases(); }
