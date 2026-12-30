// Tests of member functions for near and for far objects in 16 bits: what a near `this` cannot reach is refused, and
// two functions may differ in that alone. The errors are those of cl 1.52c, but for what `delete` says (see there).
#include "build/front/cplusplus/linker_names.hpp"
#include "core/testing.hpp"
#include "cplusplus_reading.hpp"

namespace cb::build::front::cplusplus {
namespace {

std::string errors(const std::string& source, std::string_view switches) {
    Target t = Target::of_switches(switches, Machine::Bits16);
    t.version = 800;
    t.language = Language::Cpp;
    return Reading(source, t).numbers();
}
const std::string kNear = "struct C { int k; C(); ~C(); void f(); };\n";
const std::string kBoth = "struct F { int k; F() _far; ~F() _far; void f() _far; void f(); int g() _far; };\n";

CB_TEST("front.cplusplus.far_objects.out_of_reach", [] {
    for (const char* const model : {"/AS", "/AM"}) {
        CB_CHECK_EQ(errors(kNear + "C _far* a() { return new _far C; }", model), "2512");
        CB_CHECK_EQ(errors(kNear + "void a(C _far* p) { p->f(); }", model), "2662");
        // cl 1.52c gives the memory back and destroys nothing, without a word; that is wrong, so it is an error here.
        CB_CHECK_EQ(errors(kNear + "void a(C _far* p) { delete p; }", model), "2262");
        CB_CHECK_EQ(errors(kNear + "C a; C* b() { return new C[3]; } void c(C* p) { p->f(); delete p; }", model), "");
    }
    // What is far by the model is within reach.
    CB_CHECK_EQ(errors(kNear + "C _far* a() { return new _far C; } void b(C _far* p) { p->f(); delete p; }", "/AL"),
                "");
});

CB_TEST("front.cplusplus.far_objects.within_reach", [] {
    CB_CHECK_EQ(errors(kBoth +
                           "F _far a; F _far* b() { return new _far F; } F _huge* c(int n) { return new _huge F[n]; }\n"
                           "void d(F _far* p, F* q) { p->f(); q->f(); q->g(); delete p; }",
                       "/AS"),
                "");
    CB_CHECK_EQ(errors("struct P { int k; }; P _far* a(int n) { return new _far P[n]; } P _far b;", "/AS"), "");
});

// MFC 2.5 does this with its _AFXFLOAT in every file.
CB_TEST("front.cplusplus.far_objects.bytes_that_are_copied", [] {
    for (const char* const model : {"/AS", "/AM"})
        CB_CHECK_EQ(errors("struct A { char b[4]; }; struct D : A { A m[2]; };\n"
                           "void a(D _far* p, D _far* q, D* n) { *p = *q; *p = *n; *n = *q; }",
                           model),
                    "");
});

CB_TEST("front.cplusplus.far_objects.parts", [] {
    const std::string base = "struct B { int b; B(); }; ", with_table = "struct B { virtual void f() _far; }; ";
    CB_CHECK_EQ(errors(base + "struct D : B { D() _far; }; D::D() _far {}", "/AS"), "2512");
    CB_CHECK_EQ(errors(base + "struct D { B m[2]; D() _far; }; D::D() _far {}", "/AS"), "2512");
    CB_CHECK_EQ(errors(base + "struct D : B { D() _far; }; D::D() _far {}", "/AL"), "");
    // (the constructor the compiler makes for the table is for near objects)
    CB_CHECK_EQ(errors(with_table + "struct D : B { D() _far; }; D::D() _far {}", "/AS"), "2512");
    // cl 1.52c breaks down on this one.
    CB_CHECK_EQ(errors("struct B { ~B(); }; struct D : B { ~D() _far; }; D::~D() _far {}", "/AS"), "2262");
});

CB_TEST("front.cplusplus.far_objects.near_and_far_constructors", [] {
    const std::string both = "struct D { D() _far; D(); }; ";
    CB_CHECK_EQ(errors(both + "D a; D _far b; D _far* c() { return new _far D; } D* d() { return new D; }", "/AS"), "");
    // The memory of a near object is not given back as far memory.
    CB_CHECK_EQ(errors("struct F { ~F() _far; }; void a(F* p) { delete p; }", "/AS"), "2668");
    CB_CHECK_EQ(errors("void _far* operator new(unsigned n) { return 0; } struct P { int a; };\n"
                       "P* a() { return new P; } P _far* b() { return new _far P; }",
                       "/AS"),
                "");
});

CB_TEST("front.cplusplus.far_objects.two_functions", [] {
    CB_CHECK_EQ(errors(kBoth + "void F::f() _far {} void F::f() {}", "/AS"), "");
    CB_CHECK_EQ(errors(kBoth, "/AL"), "2535"); // (there both are far)
    CB_CHECK_EQ(errors("struct D { int f() _near; int f(); };", "/AS"), "2535");
    CB_CHECK_EQ(errors("struct D { int f() _near; int f(); };", "/AL"), "");
    CB_CHECK_EQ(errors(kBoth + "int F::g() { return 3; }", "/AS"), "2511");
});

// A near reference has no segment. cl 1.52c takes a far object by value and an element of a far array all the same, and
// loses the segment.
CB_TEST("front.cplusplus.far_objects.near_references", [] {
    const std::string own = "struct A { int k; A(const A&); A& operator=(const A&); };\n";
    for (const char* const model : {"/AS", "/AM"}) {
        CB_CHECK_EQ(errors("void g(const int&); void a(int _far* p) { g(*p); }", model), "2664");
        CB_CHECK_EQ(errors("void g(int&); int _far v; void a() { g(v); }", model), "2664");
        CB_CHECK_EQ(errors("void g(int&); void a(int _far* p) { g(*p = 3); }", model), "2664");
        CB_CHECK_EQ(errors("void g(int&); void a(int _far* p) { g(p[3]); }", model), "2664");
        CB_CHECK_EQ(errors("void a(int _far* p) { int& r = *p; r = 1; }", model), "2440");
        CB_CHECK_EQ(errors("struct A { int k[3]; }; void g(A&); void a(A _far* p, A* n) { g(*p = *n); }", model),
                    "2664");
        CB_CHECK_EQ(
            errors("struct A { int k; }; struct B : A {}; void g(const A&); void a(B _far* p) { g(*p); }", model),
            "2664");
        CB_CHECK_EQ(errors(own + "void a(A* n, A _far* p) { *n = *p; }", model), "2664");
        CB_CHECK_EQ(errors(own + "void g(A); void a(A _far* p) { g(*p); }", model), "2664");
        CB_CHECK_EQ(errors("void g(int&); void g(int _far&); void a(int _far* p, int* n) { g(*p); g(*n); }", model),
                    "");
        CB_CHECK_EQ(errors("void g(const long&); void g(void (&)()); void h(); void a() { g(5); g(h); }", model), "");
    }
    CB_CHECK_EQ(errors(own + "void g(const A&); void a(A _far* p, A* n) { g(*p); *n = *p; }", "/AL"), "");
});

// So it is with what lies in a segment that is named, and with what is counted from a far pointer.
CB_TEST("front.cplusplus.far_objects.in_named_segments", [] {
    const std::string there = "_based(_segname(\"MINE\")) ";
    CB_CHECK_EQ(errors("int " + there + "v; void g(const int&); void a() { g(v); }", "/AM"), "2664");
    CB_CHECK_EQ(errors("int " + there + "v; void g(const int _far&); void a() { g(v); }", "/AM"), "");
    CB_CHECK_EQ(errors("struct A { int k; A(); }; A " + there + "v;", "/AM"), "2512");
    CB_CHECK_EQ(errors("struct A { int k; void m(); }; A " + there + "v; void a() { v.m(); }", "/AM"), "2662");
    CB_CHECK_EQ(errors("struct A { int k[3]; }; A " + there + "v; void a(A* p) { v = *p; *p = v; }", "/AM"), "");
    CB_CHECK_EQ(errors("extern int _far* p; void g(int&); void a(int _based(p)* q) { g(*q); }", "/AM"), "2664");
    CB_CHECK_EQ(errors("extern int* p; void g(int&); void a(int _based(p)* q) { g(*q); }", "/AM"), "");
});

// With /Aw and /Au the stack is not in the data segment. (cl 1.52c takes an array's name for a near pointer and near
// constructors for objects without a name, and loses the segment.)
CB_TEST("front.cplusplus.far_objects.on_a_stack_elsewhere", [] {
    for (const char* const model : {"/ASw", "/AMw", "/AMu"}) {
        CB_CHECK_EQ(errors("void g(int&); void a() { int x; g(x); }", model), "2664");
        CB_CHECK_EQ(errors("void g(int&); void a(int x) { g(x); }", model), "2664");
        CB_CHECK_EQ(errors("void g(int*); void a() { int _near x; g(&x); }", model), "2664");
        CB_CHECK_EQ(errors("void g(int*); void a() { int x[2]; g(x); }", model), "2664");
        CB_CHECK_EQ(errors("void g(const long&); void a(int n) { g(n); }", model), "2664");
        CB_CHECK_EQ(errors("void a() { int x; int* p = &x; }", model), "2440");
        CB_CHECK_EQ(errors("struct A { int k; A(); }; void a() { A x; }", model), "2512");
        CB_CHECK_EQ(errors("struct A { int k; void m(); }; void a(A x) { x.m(); }", model), "2662");
        CB_CHECK_EQ(errors("struct A { int k; A(int); }; void g(A); void a() { g(3); }", model), "2512");
        CB_CHECK_EQ(errors("void g(int*); void g(int&); int v; void a() { static int x; g(x); g(&x); g(v); }", model),
                    "");
        CB_CHECK_EQ(
            errors("struct A { int k; A(int); }; A x = 3; A y(4); A z = A(5); void a() { static A s(3); }", model), "");
        CB_CHECK_EQ(
            errors("struct A { int k[4]; }; A g(); A v; void a(A* p) { A x = *p; *p = x; v = g(); x = g(); }", model),
            "");
    }
    CB_CHECK_EQ(errors("void g(int&); void a() { int x; g(x); }", "/AM"), "");
    CB_CHECK_EQ(errors("void g(int&); void a() { int x; g(x); }", "/ALw"), "");
});

CB_TEST("front.cplusplus.far_objects.addresses_in_named_segments", [] {
    const std::string there = "int _based(_segname(\"MINE\")) ";
    CB_CHECK_EQ(errors(there + "v; void g(int*); void a() { g(&v); }", "/AM"), "2664");
    CB_CHECK_EQ(errors(there + "v; void g(int*); void g(int _far*); void a() { g(&v); }", "/AM"), "");
    CB_CHECK_EQ(errors("void g(" + there + "*); void a(int* p) { g(p); }", "/AM"), "2664");
    CB_CHECK_EQ(errors("void g(int*); void a(int _based(void)* p) { g(p); }", "/AM"), "2664");
    // (as MFC 2.5 does it)
    CB_CHECK_EQ(errors("typedef unsigned _based(_segname(\"_CODE\")) InCode;\n"
                       "void a() { static const InCode all[] = {1, 2, 3}; const InCode* p; p = all; }",
                       "/AM"),
                "");
});

CB_TEST("front.cplusplus.far_objects.names_in_named_segments", [] {
    const auto name = [](const std::string& declared) {
        Target t = Target::of_switches("/AM", Machine::Bits16);
        t.version = 800;
        t.language = Language::Cpp;
        Reading r(declared, t);
        const auto* const v = as<VariableDeclaration>(r.unit.file_scope->find(r.unit.arena.name("v")));
        return v != nullptr ? LinkerNames(r.unit).of(*v) : std::string();
    };
    CB_CHECK_EQ(name("int _based(_segname(\"MINE\")) v;"), "?v@@3HE");
    CB_CHECK_EQ(name("char _based(_segname(\"MINE\")) v[5];"), "?v@@3QEDE");
    CB_CHECK_EQ(name("int _based(_segname(\"MINE\"))* v;"), "?v@@3PM7MINE@HM71");
    // (what a pointer is based on)
    CB_CHECK_EQ(name("extern int _far w; int _based((_segment)w)* v;"), "?v@@3PMHM");
    CB_CHECK_EQ(name("extern int* w; int _based(w)* v;"), "?v@@3PM2HM2");
    CB_CHECK_EQ(name("extern int _far* w; int _based(w)* v;"), "?v@@3PM3HM3");
});

} // namespace
} // namespace cb::build::front::cplusplus
