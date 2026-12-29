// The front end's parser for C++ (build/front/cplusplus/cplusplus.hpp): what the trees are, and what is said about
// sources that are wrong. The numbers and the lines of the errors are those of Visual C++ 1.52c, 2.0 and 4.0.
#include <string>

#include "build/front/tree_text.hpp"
#include "core/testing.hpp"
#include "cplusplus_reading.hpp"

using namespace cb::build::front;
using namespace cb::build::front::cplusplus;

namespace {

std::string body(const std::string& source, const char* name, Target target = target_of(1000)) {
    Reading r(source, target);
    if (!r.said().empty()) return "? " + r.said();
    const auto* const f = as<FunctionDeclaration>(r.find(name));
    return f != nullptr && f->body != nullptr ? text_of(f->body) : "?";
}
std::string numbers(const std::string& source, int version = 1000) {
    return Reading(source, target_of(version)).numbers();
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
