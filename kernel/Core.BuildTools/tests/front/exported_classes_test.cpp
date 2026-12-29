// Classes that are exported or imported whole (build/front/cplusplus/exported_classes.cpp). The names are those Visual
// C++ 1.52c, 2.0 and 4.0 export and import for the same sources.
#include <algorithm>
#include <set>
#include <string>
#include <string_view>

#include "build/front/inline_expansion.hpp"
#include "cplusplus_reading.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;
using namespace cb::build::front::cplusplus;

namespace {

struct Module {
    explicit Module(const std::string& text, int inline_level = 0, int version = 900, bool exceptions = false)
        : reading(text, target(inline_level, version, exceptions), true) {
        CB_CHECK_EQ(reading.said(), std::string());
        expand_inline(reading.unit);
        for (const ValueDeclaration* const d : reading.unit.defined) {
            const Name name = d->link_name != nullptr ? d->link_name : d->name;
            defined.insert(*name);
            if (d->attributes.is_export) exported.insert(*name);
        }
    }
    static Target target(int inline_level, int version, bool exceptions) {
        Target t = target_of(version);
        t.inline_level = inline_level;
        t.exceptions = exceptions;
        return t;
    }
    Reading reading;
    std::set<std::string> defined, exported;
};
using Names = std::set<std::string>;
std::string listed(const Names& names) {
    std::string out;
    for (const std::string& n : names) out += n + " ";
    return out;
}

const std::string kExport = "#define API __declspec(dllexport)\n", kImport = "#define API __declspec(dllimport)\n";

} // namespace

CB_TEST("front_exported_classes.all_of_a_class_is_exported", [] {
    const Module m(
        kExport +
        "struct API B { int b; virtual int v() { return 1; } static int s; int in() { return b; } }; int B::s = 1;\n");
    CB_CHECK_EQ(listed(m.exported), listed({"??0B@@QAE@ABU0@@Z", "??0B@@QAE@XZ", "??4B@@QAEAAU0@ABU0@@Z", "??_7B@@6B@",
                                            "?in@B@@QAEHXZ", "?s@B@@2HA", "?v@B@@UAEHXZ"}));
    // Of one that is only numbers no constructor is made, but its assignment is.
    CB_CHECK_EQ(listed(Module(kExport + "struct API E { int e; };\n").exported), listed({"??4E@@QAEAAU0@ABU0@@Z"}));
    CB_CHECK_EQ(listed(Module(kExport + "struct API D { ~D() {} };\n").exported),
                listed({"??1D@@QAE@XZ", "??4D@@QAEAAU0@ABU0@@Z", "??_ED@@QAEPAXI@Z", "??_GD@@QAEPAXI@Z"}));
    CB_CHECK(Module("struct E { int e; int f() { return e; } };\n").defined.empty());
});

CB_TEST("front_exported_classes.copies_that_cannot_be_made_are_left_out", [] {
    // (nobody is told: the class only has none)
    const std::string base =
        "class O { public: virtual ~O() {} protected: O() {} private: O(const O&); void operator=(const O&); };\n";
    const Module m(kExport + base + "class API S : public O { public: S() {} }; class API T { public: S s; };\n");
    for (const char* const none :
         {"??0S@@QAE@ABV0@@Z", "??4S@@QAEAAV0@ABV0@@Z", "??0T@@QAE@ABV0@@Z", "??4T@@QAEAAV0@ABV0@@Z"})
        CB_CHECK(!m.defined.contains(none));
    CB_CHECK(m.exported.contains("??0S@@QAE@XZ") && m.exported.contains("??0T@@QAE@XZ") &&
             m.exported.contains("??_7S@@6B@"));
    CB_CHECK_EQ(listed(Module(kExport + "struct API C { const int c; C() : c(1) {} };\n").exported),
                listed({"??0C@@QAE@XZ"}));
});

CB_TEST("front_exported_classes.constructors_with_values_for_their_arguments", [] {
    const Module m(kExport + "struct API Y { int y; Y(int = 3) {} Y(Y&, int = 1) {} };\n");
    CB_CHECK(m.exported.contains("??_FY@@QAEXXZ") && m.exported.contains("??_OY@@QAEXAAU0@@Z"));
});

CB_TEST("front_exported_classes.virtual_bases", [] {
    const Module m(kExport + "struct V { ~V() {} }; struct API D : virtual V { int d; };\n");
    CB_CHECK(m.exported.contains("??_8D@@7B@") && m.exported.contains("??_DD@@QAEXXZ"));
});

CB_TEST("front_exported_classes.the_user_makes_nothing_of_an_imported_class", [] {
    const std::string text =
        kImport +
        "struct API B { int b; B() { b = 1; } virtual int v() { return 1; } int in() { return b; } static int s; };\n"
        "int f() { B b; B c = b; c = b; return c.in() + b.v() + B::s; }\nint* p = &B::s;\n";
    for (const int inline_level : {0, 1}) {
        const Module m(text, inline_level);
        for (const std::string& name : m.defined) CB_CHECK(name.find("B@@") == std::string::npos);
        CB_CHECK(m.defined.contains("?f@@YAHXZ"));
    }
});

CB_TEST("front_exported_classes.a_class_of_ones_own_with_an_imported_base", [] {
    const Module m(kImport + "struct API B { int b; virtual int v(); virtual int w() { return 1; } };\nstruct D : B { "
                             "D(); int v(); }; D::D() {} int D::v() { return 2; }\n");
    CB_CHECK(m.defined.contains("??_7D@@6B@") && !m.defined.contains("??_7B@@6B@") &&
             !m.defined.contains("?w@B@@UAEHXZ"));
});

// It is called by the function the compiler makes and by nobody else.
CB_TEST("front_exported_classes.an_inline_operator_delete_stays", [] {
    const Module m("struct E { E(); virtual ~E(); int a; void operator delete(void* p); };\n"
                   "inline void E::operator delete(void* p) { ::operator delete(p); } E::E() {} E::~E() {}\n");
    CB_CHECK(m.defined.contains("??3E@@SAXPAX@Z"));
});

CB_TEST("front_exported_classes.what_destroys_is_as_open_as_the_destructor", [] {
    const Module m(kExport + "class API X { ~X() {} }; class API Y { protected: virtual ~Y() {} };\n");
    CB_CHECK(m.exported.contains("??_GX@@AAEPAXI@Z") && m.exported.contains("??_EX@@AAEPAXI@Z"));
    CB_CHECK(m.exported.contains("??_GY@@MAEPAXI@Z"));
});

// In 16 bits (small model here) an exported class is far, and only what the module needs of it is made.
CB_TEST("front_exported_classes.in_16_bits_they_are_far", [] {
    const Module m("class __export B { public: int b; int f(const B&, B*); static int s; int in() { return b; } "
                   "virtual int w() { return b; } };\n"
                   "int __export B::f(const B& x, B* y) { return x.b + y->b; } int __export B::s = 1; int __export g() "
                   "{ return 1; }\n",
                   0, 800);
    CB_CHECK(m.exported.contains("?f@B@@RECHAFV1@PEV1@@Z") && m.exported.contains("?s@B@@2HE") &&
             m.exported.contains("?w@B@@VECHXZ"));
    CB_CHECK(m.exported.contains("?g@@ZAHXZ"));
    CB_CHECK(!m.defined.contains("?in@B@@RECHXZ"));
});

CB_TEST("front_exported_classes.in_16_bits_their_objects_lie_in_the_far_heap", [] {
    const Module m(
        "class __export C { public: int c; C(); ~C() {} }; C* f() { return new C[2]; } void g(C* c) { delete[] c; }\n"
        "struct N { int n; N(); }; N* h() { return new N; }\n",
        0, 800);
    CB_CHECK(m.defined.contains("??_EC@@RECPEXI@Z") && m.defined.contains("??_H@YCXPEXIHP6CX0@Z@Z"));
    CB_CHECK(!m.defined.contains("??_H@YCXPAXIHP6CX0@Z@Z"));
});

// Every call of them is expanded, but the object file has them all the same: a list of exported names may count on
// them.
CB_TEST("front_exported_classes.inline_functions_that_stay", [] {
    const std::string classes =
        "struct C { int c, d; C(const C& o) { c = o.c + 1; } C(int k) { c = k; } }; void t(C);\n"
        "struct N { int n; N() { n = 1; } ~N() { n = 0; } }; void h();\n";
    const auto of = [&](const std::string& body, bool exceptions = false) {
        return Module(classes + body, 1, 900, exceptions).defined;
    };
    CB_CHECK(of("void f() { t(1); }\n").contains("??0C@@QAE@H@Z"));
    CB_CHECK(!of("void f() { t(C(1)); }\n").contains("??0C@@QAE@H@Z"));
    CB_CHECK(of("void f(C& c) { t(c); }\n").contains("??0C@@QAE@ABU0@@Z"));
    CB_CHECK(!of("C f(C& c) { return c; }\n").contains("??0C@@QAE@ABU0@@Z"));
    CB_CHECK(of("void f() { N n; h(); }\n", true).contains("??1N@@QAE@XZ"));
    CB_CHECK(!of("void f() { N n; h(); }\n").contains("??1N@@QAE@XZ"));
    const std::string holder = "struct Z { C c; N n; C one() { return c; } N two() { return n; } };\n";
    CB_CHECK(of(holder + "void f(Z& z) { t(z.one()); }\n").contains("?one@Z@@QAE?AUC@@XZ"));
    CB_CHECK(!of(holder + "int f(Z& z) { return z.one().c; }\n").contains("?one@Z@@QAE?AUC@@XZ"));
    CB_CHECK(of(holder + "int f(Z& z) { return z.two().n; }\n", true).contains("?two@Z@@QAE?AUN@@XZ"));
});
