// C++ made C (build/front/cplusplus/lowering.hpp): the trees the generators get, and whole sources through both.
//
// That programs made this way do what Visual C++ 2.0's and 4.0's do was seen on Windows, linked with their libraries.
#include <map>
#include <string>
#include <vector>

#include "build/codegen16/codegen16.hpp"
#include "build/codegen32/codegen32.hpp"
#include "build/front/compile.hpp"
#include "build/front/tree_text.hpp"
#include "core/testing.hpp"
#include "cplusplus_reading.hpp"

using namespace cb::build::front;
using namespace cb::build::front::cplusplus;

namespace {

// What stands in the unit under a name the linker sees: a function's body or a variable's first value.
std::string made(const Reading& r, const std::string& link_name) {
    for (const ValueDeclaration* const d : r.unit.defined) {
        if (d->link_name == nullptr || *d->link_name != link_name) continue;
        if (const auto* const f = as<FunctionDeclaration>(d)) return text_of(f->body);
        const auto* const v = as<VariableDeclaration>(d);
        return v != nullptr && v->initializer != nullptr ? text_of(v->initializer) : "";
    }
    return "(there is none)";
}

Target with_exceptions(int version) {
    Target t = target_of(version);
    t.exceptions = true;
    return t;
}

const char* const kClasses = R"(
struct A { int x; A(int k); ~A(); virtual int f(int); };
struct B : A { int y; B() : A(3), y(4) {} int f(int k) { return A::f(k) + y; } };
int use(A* a) { return a->f(2); }
int made() { B b; return b.f(1); }
A give(int k) { return A(k); }
void put(A a, const int& r);
void call() { put(give(5), 7); }
int A::*pm = &A::x;
)";

// Everything at once, and nothing of a library.
const char* const kAll = R"(
typedef unsigned size_t;
void* operator new(size_t); void operator delete(void*);
int start();
struct V { int v; V() : v(1) {} virtual int f() { return v; } virtual ~V() {} };
struct A : virtual V { int a; A() : a(2) {} int f() { return a + v; } ~A() { a = 0; } };
struct B : virtual V { int b; B() : b(3) {} virtual int g() { return b + v; } };
struct C : A, B { int c; C() : c(4) {} int f() { return a + b + c + v; } int g() { return f(); } int h(int k) { return c - k; } };
struct S { int a[5]; };
S sum(const S& x, S y) { for (int i = 0; i < 5; i++) y.a[i] += x.a[i]; return y; }
template <class T, int N> struct Stack { T all[N]; int n; Stack() : n(0) {} void push(const T& t) { all[n++] = t; } T pop() { return all[--n]; } };
int outside = start(); static C object; S list = { 1, 2, 3 };
int statics(int k) { static C in; static int n = k; return in.f() + n++; }
int (C::*which)(int) = &C::h; int C::*member = &C::c; int (C::*through)() = &C::g;
int all(C* c, int k) {
    C copy(*c), *many = new C[3]; copy = many[1]; delete[] many;
    Stack<S, 4> s; S one = { { k } }; s.push(one); s.push(sum(s.pop(), list));
    int& r = k ? k : one.a[1]; r += 3; (r = 4)++;
    B* b = c; V& v = *b;
    if (which && member != 0) k = (c->*which)(2) + (copy.*through)() + c->*member;
    return b->g() + v.f() + k + s.n;
}
)";

const char* const kThrows = R"(
struct T { int n; T(int k) : n(k) {} T(const T& t) : n(t.n) {} ~T() { n = 0; } };
struct E { int c; }; struct F : E { int d; };
int f(int k) { if (k == 1) throw k; if (k == 2) { F x; throw x; } if (k == 3) throw T(k); if (k == 4) throw "text"; return k; }
int g(int k) {
    for (;;) {
        T a(k);
        try { T b(T(1).n + f(k)); if (b.n) return b.n; }
        catch (int i) { if (i) break; continue; }
        catch (const E& e) { return e.c; }
        catch (T t) { try { f(t.n); } catch (...) { throw; } }
        catch (const char*) { goto out; }
    }
out:
    T* p = new T(f(2)); delete p;
    return 0;
}
)";

// cl's exit code and all it wrote.
std::string through_the_generators(const char* source, int version) {
    Host host;
    host.read = [&](const std::string& path) -> std::optional<std::string> {
        return path == "a.cpp" ? std::optional<std::string>(source) : std::nullopt;
    };
    std::size_t bytes = 0;
    host.write = [&](const std::string&, const std::vector<std::uint8_t>& made) {
        bytes = made.size();
        return true;
    };
    host.generators_16.optimizing = [](cb::build::codegen16::Function& f) { return cb::build::codegen16::generate(f); };
    host.generators_32.optimizing = [](cb::build::codegen16::Function& f) { return cb::build::codegen32::generate(f); };
    host.generators_32.whole = [](cb::build::codegen32::whole::Function& f) {
        return cb::build::codegen32::whole::generate(f);
    };
    host.cpp = [](Unit& unit) { return make_cpp_parts(unit, "a.cpp"); };
    const bool is_16 = version < 900;
    std::vector<std::string> arguments{"/c", "/Ox", "a.cpp"};
    if (!is_16) arguments.insert(arguments.begin(), "/GX");
    CommandLine line = CommandLine::parse(arguments, is_16 ? Machine::Bits16 : Machine::Bits32, host.read);
    line.target.version = version;
    const Compiled done = compile(line, host);
    return bytes == 0 ? "nothing written: " + done.out : done.out;
}

} // namespace

CB_TEST("front_cplusplus_lowering.calls", [] {
    const Reading r(kClasses, target_of(1000), true);
    CB_CHECK_EQ(r.said(), "");
    // (by way of the table, whose place is the object's first word)
    CB_CHECK_EQ(made(r, "?use@@YAHPAUA@@@Z"), "{ return (call (value (* (value (* (as 'int (***)(struct A *, int)' "
                                              "(value a)))))) (value a) 2); }");
    // An object is destroyed behind the value that is returned; one that is returned is made where the caller says.
    CB_CHECK_EQ(
        made(r, "?made@@YAHXZ"),
        "{ (call {constructor} (& b)); (= $T1 (call f (& b) 1)); (call {destructor} (& b)); return (value $T1); }");
    CB_CHECK_EQ(made(r, "?give@@YA?AUA@@H@Z"),
                "{ (call {constructor} (value $result) (value k)); return (value $result); }");
    CB_CHECK_EQ(made(r, "?call@@YAXXZ"), "{ (call put (value (* (, (call give (& $T2) 5) (& $T2)))) (as 'const int *' "
                                         "(, (= $T3 7) (& $T3)))); }");
    CB_CHECK_EQ(made(r, "?pm@@3PQA@@HQ1@"), "4");
});

CB_TEST("front_cplusplus_lowering.constructors_and_destructors", [] {
    const Reading r(kClasses, target_of(1000), true);
    CB_CHECK_EQ(made(r, "??0B@@QAE@XZ"),
                "{ (call {constructor} (as 'struct A *' (value this)) 3); (= (* (as 'void (_cdecl ***)(void)' (value "
                "this))) (as 'void (_cdecl **)(void)' (& ??_7B@@6B@))); (= (. (* (value this)) y) 4); return (value "
                "this); }");
    // Nobody wrote it.
    CB_CHECK_EQ(made(r, "??1B@@QAE@XZ"),
                "{ (= (* (as 'void (_cdecl ***)(void)' (value this))) (as 'void (_cdecl **)(void)' (& ??_7B@@6B@))); "
                "(call {destructor} (as 'struct A *' (value this))); }");
    CB_CHECK_EQ(made(r, "??_7B@@6B@"), "{0=(as 'void (_cdecl *)(void)' (address f))}");
});

CB_TEST("front_cplusplus_lowering.this_is_pushed_last_in_16_bits", [] {
    const Reading r(kClasses, target_of(800), true);
    CB_CHECK_EQ(made(r, "?use@@YAHPAUA@@@Z"), "{ return (call (value (* (value (* (as 'int (_pascal ***)(int, struct "
                                              "A *)' (value a)))))) 2 (value a)); }");
    CB_CHECK_EQ(made(r, "?give@@YA?AUA@@H@Z"),
                "{ (call {constructor} (value k) (value $result)); return (value $result); }");
});

CB_TEST("front_cplusplus_lowering.only_what_is_used_is_made", [] {
    const Reading r("struct A { int x; int f() { return x; } int g() { return 1; } }; inline int h() { return 2; } "
                    "int k(A* a) { return a->g(); }",
                    target_of(1000), true);
    CB_CHECK_EQ(r.unit.defined.size(), 2u);
    CB_CHECK_EQ(made(r, "?g@A@@QAEHXZ"), "{ return 1; }");
});

CB_TEST("front_cplusplus_lowering.a_frame_only_where_something_is_to_be_undone", [] {
    const Reading r("struct T { T(); ~T(); }; void f(); void a() { f(); } void b() { T t; f(); } "
                    "int c() { try { f(); } catch (int i) { return i; } return 0; }",
                    with_exceptions(1000), true);
    const auto frame = [&](const std::string& name) -> const CppFrame* {
        for (const ValueDeclaration* const d : r.unit.defined)
            if (const auto* const f = as<FunctionDeclaration>(d); f != nullptr && *f->link_name == name)
                return f->frame;
        return nullptr;
    };
    CB_CHECK(frame("?a@@YAXXZ") == nullptr);
    const CppFrame *const b = frame("?b@@YAXXZ"), *const c = frame("?c@@YAHXZ");
    CB_CHECK(b != nullptr && b->cleanups.size() == 1 && b->handlers.empty());
    CB_CHECK(c != nullptr && c->cleanups.empty() && c->handlers.size() == 1);
});

CB_TEST("front_cplusplus_lowering.the_generators_take_it", [] {
    for (const int version : {800, 900, 1000}) CB_CHECK_EQ(through_the_generators(kAll, version), "a.cpp\n");
    for (const int version : {900, 1000}) CB_CHECK_EQ(through_the_generators(kThrows, version), "a.cpp\n");
});
