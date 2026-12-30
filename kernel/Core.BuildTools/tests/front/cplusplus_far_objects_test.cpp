// Tests of member functions for near and for far objects in 16 bits: what a near `this` cannot reach is refused, and
// two functions may differ in that alone. The errors are those of cl 1.52c, but for what `delete` says (see there).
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

} // namespace
} // namespace cb::build::front::cplusplus
