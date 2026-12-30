// The front end's parser for C++ (build/front/cplusplus/cplusplus.hpp): what the trees are, and what is said about
// sources that are wrong. The numbers and the lines of the errors are those of Visual C++ 1.52c, 2.0 and 4.0.
#include <algorithm>
#include <string>
#include <tuple>

#include "build/front/cplusplus/class_members.hpp"
#include "build/front/tree_text.hpp"
#include "core/testing.hpp"
#include "cplusplus_reading.hpp"

using namespace cb::build::front;
using namespace cb::build::front::cplusplus;

namespace {

std::string body(const std::string& source, const char* name, Target target = target_of(1000)) {
    target.exceptions = true;
    Reading r(source, target);
    if (!r.said().empty()) return "? " + r.said();
    const auto* const f = as<FunctionDeclaration>(r.find(name));
    return f != nullptr && f->body != nullptr ? text_of(f->body) : "?";
}
std::string numbers(const std::string& source, int version = 1000) {
    Target target = target_of(version);
    target.exceptions = true;
    return Reading(source, target).numbers();
}

const std::string kPoint =
    "struct Point { int x, y; Point() : x(0), y(0) {} Point(int a, int b) : x(a), y(b) {}\n"
    "Point operator+(const Point& o) const { return Point(x + o.x, y + o.y); }\n"
    "Point& operator+=(const Point& o) { x += o.x; return *this; } operator int() const { return x; } };\n";

} // namespace

CB_TEST("front_cplusplus.objects_and_operators", [] {
    CB_CHECK_EQ(
        body(kPoint + "int f() { Point p = Point(1, 2) + Point(3, 4); p += p; return p; }", "f"),
        "{ struct Point p = (with (call (. (temporary (construct 'struct Point' 1 2)) operator +) (as 'const struct "
        "Point' (temporary (construct 'struct Point' 3 4))))); (call (. p operator +=) (as 'const struct Point' p)); "
        "return (call (. p {conversion})); }");
});

CB_TEST("front_cplusplus.virtual_calls_and_bases", [] {
    const std::string shapes =
        "struct Shape { virtual ~Shape() {} virtual int area() = 0; Shape* next; };\n"
        "struct Square : Shape { int w; Square(int a) : w(a) {} int area() { return w * w; } };\n";
    CB_CHECK_EQ(
        body(shapes + "int f(Shape* s) { return s->area() + s->next->area(); }", "f"),
        "{ return (+ (virtual (. (* (value s)) area)) (virtual (. (* (value (. (* (value s)) next))) area))); }");
    CB_CHECK_EQ(body(shapes + "int f() { Square q(3); return q.area() + q.Square::area(); }", "f"),
                "{ struct Square q = (construct 'struct Square' 3); return (+ (call (. q area)) (call (. q area))); }");
    CB_CHECK_EQ(body(shapes + "Shape* f() { return new Square(5); }", "f"),
                "{ return (base 'struct Shape *' (new 'struct Square' (construct 'struct Square' 5))); }");
});

CB_TEST("front_cplusplus.overloads_and_defaults", [] {
    CB_CHECK_EQ(
        body("int over(int); int over(double); int over(const char*); inline int twice(int x = 2) { return x * 2; }\n"
             "int f() { return twice() + over(1) + over(2.5) + over(\"x\"); }",
             "f"),
        "{ return (+ (+ (+ (call twice 2) (call over 1)) (call over 2.5'double')) (call over (as 'const char *' "
        "(address \"x.\")))); }");
});

CB_TEST("front_cplusplus.templates", [] {
    CB_CHECK_EQ(body("template<class T> T most(T a, T b) { return a > b ? a : b; }\n"
                     "template<class T, int N> class Stack { T items[N]; int top; public: Stack() : top(0) {}\n"
                     "void push(const T& x) { items[top++] = x; } T pop(); };\n"
                     "template<class T, int N> T Stack<T, N>::pop() { return items[--top]; }\n"
                     "int f() { Stack<int, 8> s; s.push(most(4, 5)); return s.pop(); }",
                     "f"),
                "{ class Stack<int,8> s = (construct 'class Stack<int,8>'); (with (call (. s push) (as 'const int' "
                "(temporary (call most 4 5))))); return (call (. s pop)); }");
});

CB_TEST("front_cplusplus.exceptions_namespaces_and_member_pointers", [] {
    CB_CHECK_EQ(
        body("struct Bad { int code; Bad(int c) : code(c) {} };\n"
             "int f(int n) { try { if (n) throw Bad(n); } catch (Bad& b) { return b.code; } catch (...) { throw; } "
             "return 0; }",
             "f"),
        "{ try { if (value n) (throw (construct 'struct Bad' (value n))); } catch struct Bad &b { return (value (. b "
        "code)); } catch ... { (throw -); } return 0; }");
    CB_CHECK_EQ(
        body("namespace N { int v = 2; int g(int a) { return a + v; } } using namespace N; int f() { return g(3) "
             "+ N::g(4); }",
             "f"),
        "{ return (+ (call g 3) (call g 4)); }");
    CB_CHECK_EQ(body("struct A { int a; int get(int k) { return a + k; } }; typedef int (A::*Get)(int);\n"
                     "int f(A& a, Get g, int A::*m) { g = &A::get; return (a.*g)(1) + a.*m; }",
                     "f"),
                "{ (= g (member get)); return (+ (call (.* a (value g)) 1) (value (.* a (value m)))); }");
});

CB_TEST("front_cplusplus.c_s_own_operators_take_part", [] {
    const auto of = [](const std::string& members, const std::string& use) {
        return numbers("struct S { S(int); " + members + " }; void f(S s, unsigned k, char* p) { " + use + "; }");
    };
    CB_CHECK_EQ(of("int operator[](int) const; operator char*();", "s[1]"), "");
    CB_CHECK_EQ(of("int operator[](int) const; operator char*();", "s[k]"), "2666");
    CB_CHECK_EQ(of("int operator[](int) const; operator long();", "s[2L]"), "");
    CB_CHECK_EQ(of("S operator+(int) const; operator long();", "s + 'c'"), "2666");
    CB_CHECK_EQ(of("S operator+(const char*) const; operator char*();", "s + p"), "");
    CB_CHECK_EQ(of("S operator+(const char*) const; operator char*();", "s + 5"), "");
    CB_CHECK_EQ(of("operator int() const; S operator<<(const S&);", "s << 5L"), "2666");
    CB_CHECK_EQ(of("operator int() const; S& operator+=(const S&);", "s += 5"), "");
});

CB_TEST("front_cplusplus.conversions_of_a_class_and_its_bases", [] {
    const std::string classes = "struct B { operator char*(); operator int(); }; struct D : B { operator const char*() const; }; struct L : B { operator long(); }; struct M : L {};\n"
                                "void pk(const char*); void ni(int); extern int k;\n";
    // (a const function of its own before one of the base)
    CB_CHECK_EQ(body(classes + "void f(D& x) { pk(x); }", "f").find("struct B"), std::string::npos);
    CB_CHECK(body(classes + "void f(D& x) { ni(x); }", "f").find("struct B") != std::string::npos);
    for (const auto& [version, use, said] : {std::tuple{900, "k = x * 2", "2593"}, {1000, "k = x * 2", ""}}) CB_CHECK_EQ(numbers(classes + "void f(L& x) { " + use + "; }", version), said);
    // (one base is as good as another)
    for (const int version : {900, 1000}) CB_CHECK_EQ(numbers(classes + "void f(M& x) { k = x * 2; }", version), "2593");
});

// Which of a class's conversions is taken (measured with some 3800 uses for each compiler). `conversions`: "char*, int const";
// the answer is the result's type, with a ' for a const function, or the error.
CB_TEST("front_cplusplus.which_conversion_of_a_class_is_taken", [] {
    const auto taken = [](int version, const std::string& conversions, const std::string& use, bool is_const = false) {
        std::string members;
        for (std::size_t at = 0; at < conversions.size();) {
            const std::size_t end = std::min(conversions.find(", ", at), conversions.size());
            std::string type = conversions.substr(at, end - at);
            const bool of_const = type.ends_with('\'');
            if (of_const) type.pop_back();
            members += "operator " + type + "()" + (of_const ? " const" : "") + "; ";
            at = end + 2;
        }
        Reading r("struct C { " + members + "}; void pc(char*); void pk(const char*); void pv(const void*); void ni(int); void nl(long); void nd(double); extern int k; extern char* p;\n" +
                      "void f(" + (is_const ? "const " : "") + "C& x) { " + use + "; }",
                  target_of(version));
        if (!r.said().empty()) return r.numbers();
        std::string out;
        const auto* const c = as<ClassDeclaration>(r.find("C"));
        for (const FunctionDeclaration* const f : functions_of(c->members->find(conversion_name(r.unit.arena))))
            if (f->is_used) out += (out.empty() ? "" : " ") + text_of(f->function_type()->result) + (f->function_type()->of_this.is_const ? "'" : "");
        if (const std::size_t at = out.find(" *"); at != std::string::npos) out.erase(at, 1);
        return out;
    };
    for (const int version : {800, 900}) {
        // The object's const does not count: a result that fits exactly is best, and all others are alike.
        CB_CHECK_EQ(taken(version, "char*, const char*'", "pk(x)").ends_with("'"), true);
        CB_CHECK_EQ(taken(version, "int, long'", "nl(x)"), "long'");
        CB_CHECK_EQ(taken(version, "int, long'", "nd(x)"), "2667");
        CB_CHECK_EQ(taken(version, "int", "ni(x)", true), "int");
        CB_CHECK_EQ(taken(version, "int, int'", "ni(x)"), "int'");      // the last one
        CB_CHECK_EQ(taken(version, "int', int", "ni(x)"), "int");
        CB_CHECK_EQ(taken(version, "int, long'", "k = x + 1"), "2593");
    }
    CB_CHECK_EQ(taken(1000, "char*, const char*'", "pk(x)"), "char*");
    CB_CHECK_EQ(taken(1000, "char*, const char*'", "pk(x)", true), "const char*'");
    CB_CHECK_EQ(taken(1000, "char*, const char*", "pk(x)"), "const char*");
    CB_CHECK_EQ(taken(1000, "int, long'", "nl(x)"), "int");
    CB_CHECK_EQ(taken(1000, "int, long", "nd(x)"), "2667");
    CB_CHECK_EQ(taken(1000, "int", "ni(x)", true), "2664");
    CB_CHECK_EQ(taken(1000, "int, long'", "k = x + 1"), "int");
    CB_CHECK_EQ(taken(1000, "char*, const char*'", "k = x == 0"), "char*");
    CB_CHECK_EQ(taken(1000, "char*, int*'", "k = x == 0"), "2593");
    for (const int version : {900, 1000}) {
        CB_CHECK_EQ(taken(version, "char*, void*", "pv(x)"), "2667");
        // What an operator does not take is not looked at.
        CB_CHECK_EQ(taken(version, "char*, int'", "k = x == 0"), "int'");
        CB_CHECK_EQ(taken(version, "char*, int'", "k = x[1]"), "char*");
        CB_CHECK_EQ(taken(version, "char*, void*", "k = *x"), "char*");
        CB_CHECK_EQ(taken(version, "void*, char*", "k = x == p"), "char*");
        CB_CHECK_EQ(taken(version, "char*, int'", "switch (x) { case 1: k = 2; }"), "int'");
        CB_CHECK_EQ(taken(version, "char*, const char*", "if (x) k = 1"), "char*");
        CB_CHECK_EQ(taken(version, "char*, int'", "k = x + 1"), "2593");
    }
});

// (GRIDFONT among the samples of 2.0; no compiler has a word for it, even at the highest level)
CB_TEST("front_cplusplus.a_conversion_of_a_const_object_before_4_0", [] {
    const std::string classes = "struct H { int x; }; struct F { H h; operator H(); }; struct N { operator int(); }; void take(H); void number(int);\n";
    const std::string uses = classes + "void t(const F& f, const N* n) { take(f); H h = f; number(*n); if (*n) number(*n + 1); }";
    CB_CHECK_EQ(numbers(uses, 800), "");
    CB_CHECK_EQ(numbers(uses, 900), "");
    CB_CHECK_EQ(numbers(classes + "void t(const F& f) { take(f); }", 1000), "2664");
    for (const int version : {800, 900, 1000}) {
        if (version >= 900) CB_CHECK_EQ(numbers(classes + "void t(const F& f) { (H)f; }", version), "");
        CB_CHECK_EQ(numbers(classes + "void t(const F& f) { f.operator H(); }", version), "2662");
    }
});

// (XALLOC among the samples of 2.0)
CB_TEST("front_cplusplus.a_constructor_called_by_name", [] {
    const std::string classes = "struct E { int a; E(); E(int); ~E(); void m(int); }; struct G : E { G(); void g(int); }; struct U { int a; };\n";
    for (const int version : {800, 900, 1000}) {
        CB_CHECK_EQ(numbers(classes + "void E::m(int t) { this->E::E(t); E::E(t); } void G::g(int t) { this->E::E(t); this->G::G(); }\n"
                                      "int f(E& r, U* u) { u->U::U(); u->U::U(*u); r.E::E(r); return r.E::E(1).a; }", version), "");
        const std::string wrong = "2273";
        CB_CHECK_EQ(numbers(classes + "void f(E* p) { p->E(1); }", version), "2039");
        CB_CHECK_EQ(numbers("struct S { enum X { A }; typedef int T; struct I {}; }; void f(S* p) { p->X; }", version), wrong);
        CB_CHECK_EQ(numbers("struct S { enum X { A }; typedef int T; struct I {}; }; void f(S* p) { p->S::T; }", version), wrong);
        CB_CHECK_EQ(numbers(classes + "void f(E* p) { p->E::E; }", version), wrong);
        CB_CHECK_EQ(numbers(classes + "void f(U* p) { p->U::U(1); }", version), "2665");
    }
});

CB_TEST("front_cplusplus.a_union_without_a_name_is_a_variable", [] {
    for (const int version : {800, 900, 1000}) {
        CB_CHECK_EQ(numbers("static union { long a; int b; struct { char low, high; } parts; }; int* p = &b;\n"
                            "int f() { a = 2; { union { long a; union { int c; char d; }; }; c = 1; a = d; } parts.low = 1; return b + ::b; }\n"
                            "int g() { static union { int c; char d; }; return ++c; }", version), "");
        CB_CHECK_EQ(numbers("union { long a; int b; }; int f() { return b; }", version), "2646");
        CB_CHECK_EQ(numbers("int f() { extern union { long a; int b; }; return b; }", version), "2646");
        CB_CHECK_EQ(numbers("int a; static union { long a; int b; };", version), "2371");
        CB_CHECK_EQ(numbers("static struct { long a; int b; }; int f() { return b; }", version), "2065");
    }
    const std::string text = body("int f() { union { long a; int b; }; a = 2; return b; }", "f");
    CB_CHECK(text.find(" a)") != std::string::npos && text.find(" b)") != std::string::npos);
});

CB_TEST("front_cplusplus.modifiers_begin_a_declarator", [] {
    CB_CHECK_EQ(
        numbers("int f(void (_cdecl*)(void)); int g(void (_far _pascal*)(void)); int s = sizeof(int (_cdecl*)(int));",
                800),
        "");
});

CB_TEST("front_cplusplus.errors", [] {
    const std::string p = "class P { int hidden; void f(); public: P(); private: P(const P&); };\n";
    CB_CHECK_EQ(numbers(p + "int a(P& p) { return p.hidden; } void b(P& p) { p.f(); }"), "2248 2248");
    CB_CHECK_EQ(numbers("struct V { virtual void f() = 0; }; V v;"), "2259");
    CB_CHECK_EQ(numbers("int& r; const int c;"), "2530 2734");
    CB_CHECK_EQ(numbers("struct R { int& x; R() {} };", 800), "2758");
    CB_CHECK_EQ(numbers("void amb(int, long); void amb(long, int); void t() { amb(1, 1); }"), "2666");
    CB_CHECK_EQ(numbers("int u() { return nothing; }"), "2065");
    const auto caught = [](const std::string& handlers) {
        return numbers("struct A { int a; }; struct B : A { int b; }; void t() { try { } " + handlers + " }");
    };
    CB_CHECK_EQ(caught("catch (const A&) {} catch (A&) {} catch (B*) {} catch (const A*) {}"), "2312");
    CB_CHECK_EQ(caught("catch (int&) {} catch (int) {} catch (unsigned) {}"), "2313");
    CB_CHECK_EQ(caught("catch (A*) {} catch (const B*) {} catch (B*&) {}"), "2314 2315");
    CB_CHECK_EQ(caught("catch (int) {} catch (int&) {} catch (int*) {} catch (const int*) {}"), "2315");
    CB_CHECK_EQ(Reading(p + "int a(P& p) { return p.hidden; }").said(),
                "a.cpp(2) : error C2248: 'hidden' : cannot access private member declared in class 'P'");
});

CB_TEST("front_cplusplus.jumps_past_first_values", [] {
    const auto in_switch = [](const std::string& body) {
        return "int f(int n) { switch (n) { " + body + " } return 0; }";
    };
    CB_CHECK_EQ(numbers(in_switch("case 1: int i = 3; return i; case 2: return 4;")), "2360");
    CB_CHECK_EQ(
        numbers(in_switch("case 1: int i = 3; int j = 4; static int t = 5; return i + j + t; default: return 4;")),
        "2361 2361 2361");
    CB_CHECK_EQ(numbers(in_switch("case 1: { int i = 3; return i; } case 2: return 4;")), "");
    CB_CHECK_EQ(numbers(in_switch("case 1: int i; i = 3; return i; case 2: return 4;")), "");
    CB_CHECK_EQ(numbers(in_switch("case 1: for (int i = 0; i < 3; i++) n++; break; case 2: return 4;")), "2360");
    CB_CHECK_EQ(numbers("struct A { A(); }; " + in_switch("case 1: A a[3]; break; case 2: return 4;")), "2360");
    CB_CHECK_EQ(numbers("struct A { ~A(); }; " + in_switch("case 1: A a; break; case 2: return 4;")), "");
    // (of a variable outside the inner switch there is nothing to say)
    CB_CHECK_EQ(numbers("int f(int n) { int k = 3; " + std::string("switch (n) { case 1: return k; } return 0; }")),
                "");

    CB_CHECK_EQ(numbers("int f(int n) { if (n) goto x; int i = 3; n = i; x: return n; }"), "2362");
    CB_CHECK_EQ(numbers("int f(int n) { x: int i = 3; if (n) goto x; return i; }"), "");
    CB_CHECK_EQ(numbers("int f(int n) { goto x; { int m = 2; { int i = m; x: n = 1; } } return n; }"), "2362 2362");
    // One for each goto, but nothing at a later label about a variable that was named.
    CB_CHECK_EQ(
        numbers("int f(int n) { if (n) goto x; int k = 1; if (n > 3) goto x; int i = 3; n = i + k; x: return n; }"),
        "2362 2362 2362");
    CB_CHECK_EQ(numbers("int f(int n) { if (n) goto x; if (n > 3) goto y; int i = 3; n = i; y: n++; x: return n; }"),
                "2362");
});

CB_TEST("front_cplusplus.members_without_an_object", [] {
    const std::string a = "struct A { int k; static int s(); int f(int n); };\n";
    CB_CHECK_EQ(numbers(a + "int A::s() { return k; }"), "2597");
    CB_CHECK_EQ(numbers(a + "int g(int n) { return n & A::k; }"), "2597");
    CB_CHECK_EQ(numbers(a + "int A::*g() { return &A::k; } int A::*h() { return &(A::k); }"), "");
    CB_CHECK_EQ(numbers(a + "int A::f(int n = k) { return n; }"), "2648");
    CB_CHECK_EQ(numbers(a + "int A::s() { return sizeof(k); }"), "2070");
    CB_CHECK_EQ(numbers(a + "int A::s() { return this != 0; }"), "2671");
    CB_CHECK_EQ(numbers("int g() { return this != 0; }"), "2673");
    const std::string inner = "struct A { int k; class I { static int g() { return k; } }; };";
    CB_CHECK_EQ(numbers(inner, 800), "2597");
    CB_CHECK_EQ(numbers(inner), "2327");
});

CB_TEST("front_cplusplus.classes_nobody_can_make", [] {
    const std::string a = "struct A { const int k; };";
    CB_CHECK_EQ(numbers(a, 800), "2610");
    CB_CHECK_EQ(numbers(a, 900), "2610");
    CB_CHECK_EQ(numbers(a), "");
    CB_CHECK_EQ(numbers(a + " struct B : A {}; B b;"), "2512");
    CB_CHECK_EQ(numbers(a + " struct B { A a; }; B b;", 800), "2610 2610 2512");
    CB_CHECK_EQ(numbers(a + " A x = {3};"), "2552");
    CB_CHECK_EQ(numbers(a + " const A x;"), "2734 2512");
    CB_CHECK_EQ(numbers("struct A { int& r; }; void f() { new A; }"), "2512");
    CB_CHECK_EQ(numbers("struct A { const int k; A(int n) : k(n) {} static const int s; }; A a(3);", 800), "");
    CB_CHECK_EQ(numbers("struct A { const int k[2]; A(); }; A::A() {}", 800), "");
});

CB_TEST("front_cplusplus.names_of_a_class_before_and_in_its_members", [] {
    for (const int version : {800, 900, 1000}) {
        CB_CHECK_EQ(numbers("struct A { int k; A::A() { k = 1; } A::~A() {} int A::f() { return k; } };", version), "");
        const std::string a = "struct A { enum K { a, b }; struct D { int n; }; int f(D& d); int g(enum K k); "
                              "enum K h(); static int t[]; private: static int s(); };\n";
        CB_CHECK_EQ(numbers(a + "int A::f(D& d) { return d.n; }", version), "");
        CB_CHECK_EQ(numbers(a + "int A::g(enum K k) { enum K l = b; return k + l; }", version), "");
        CB_CHECK_EQ(numbers(a + "enum A::K A::h() { return a; }", version), "");
        CB_CHECK_EQ(numbers(a + "int A::t[] = { s(), b };", version), "");
        CB_CHECK_EQ(numbers(a + "int t[] = { A::s() };", version), "2248");
        CB_CHECK_EQ(numbers("struct N { int z; }; struct A { struct N { int n; }; int f(struct N* p); };\n"
                            "int A::f(struct N* p) { return p->n; }",
                            version),
                    "");
    }
});

CB_TEST("front_cplusplus.a_function_s_address_as_a_pointer_to_void", [] {
    const std::string f = "int g(void*); long h(int); long (*f)(int);\n";
    CB_CHECK_EQ(numbers(f + "int x(void* p) { p = f; p = h; return g(f) + g(&h); } void* y() { return f; }"), "");
    CB_CHECK_EQ(numbers(f + "void x(void* p) { f = p; }"), "2446");
    CB_CHECK_EQ(numbers("long (__far* f)(int); void x() { void __near* p = f; }", 800), "2440");
    CB_CHECK_EQ(numbers("long (__near* f)(int); void x() { void __far* p = f; }", 800), "");
});

CB_TEST("front_cplusplus.casts_of_pointers_to_members", [] {
    const std::string c = "struct T { int t; }; struct U { int u; };\n"
                          "struct W : T { int w; void f(); void g(int); void o(int); void o(); };\n"
                          "typedef void (T::*H)(); typedef void (T::*I)(int);\n";
    // The class or the type of the member, not both.
    CB_CHECK_EQ(numbers(c + "H a = (H)&W::f; I b = (I)&W::g; H d = (H)(I)&W::g;"), "");
    CB_CHECK_EQ(numbers(c + "H a = (H)&W::g;"), "2642");
    CB_CHECK_EQ(numbers(c + "int U::*p; void f() { int T::*q = (int T::*)p; }"), "2642");
    CB_CHECK_EQ(numbers(c + "int T::*p; void f() { long T::*q = (long T::*)p; H h = (H)p; }"), "2642");
    // (a member that says nothing of how it is called is _pascal in 16 bits)
    const std::string p = "struct T { int t; }; struct W : T { void p(); void _cdecl c(); };\n"
                          "typedef void (_pascal T::*H)();\n";
    CB_CHECK_EQ(numbers(p + "H a = (H)&W::p;", 800), "");
    CB_CHECK_EQ(numbers(p + "H a = (H)&W::c;", 800), "2642");
    // (a function's const is part of its type)
    CB_CHECK_EQ(numbers("struct T { void c() const; }; void (T::*a)() = &T::c; void (T::*b)() const = &T::c;"), "2440");
    CB_CHECK_EQ(numbers("struct T { void c() const; }; int f(void (T::*)()); int f(void (T::*)() const);\n"
                        "int x() { return f(&T::c); }"),
                "");
    // Of several functions the one of the type that is written, of a class that has T as a base.
    CB_CHECK_EQ(numbers(c + "H a = (H)&W::o; I b = (I)&W::o;"), "");
    CB_CHECK_EQ(numbers(c + "H a = &W::o;"), "2563");
    CB_CHECK_EQ(numbers(c + "typedef void (T::*L)(long); L a = (L)&W::o;"), "2563");
});

CB_TEST("front_cplusplus.a_declaration_behind_the_definition_leaves_its_parameters", [] {
    Reading r("int g(int n, int m) { return n - m; } int g(int, int other = 7); int h() { return g(9); }");
    CB_CHECK_EQ(r.said(), "");
    const auto* const g = as<FunctionDeclaration>(r.find("g"));
    CB_CHECK(g != nullptr && g->parameters.size() == 2);
    if (g == nullptr || g->parameters.size() != 2) return;
    CB_CHECK(g->parameters[0]->name != nullptr && *g->parameters[0]->name == "n");
    CB_CHECK(g->parameters[1]->name != nullptr && *g->parameters[1]->name == "m");
    CB_CHECK(g->parameters[1]->default_value != nullptr);
});
