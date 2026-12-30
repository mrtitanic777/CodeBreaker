// C++ made C (build/front/cplusplus/lowering.hpp): the trees the generators get, and whole sources through both.
//
// That programs made this way do what Visual C++ 2.0's and 4.0's do was seen on Windows, linked with their libraries.
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "build/codegen16/codegen16.hpp"
#include "build/codegen32/codegen32.hpp"
#include "build/front/compile.hpp"
#include "build/front/cplusplus/linker_names.hpp"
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
std::string through_the_generators(const char* source, int version, std::string* object = nullptr,
                                   const char* optimizing = "/Ox") {
    Host host;
    host.read = [&](const std::string& path) -> std::optional<std::string> {
        return path == "a.cpp" ? std::optional<std::string>(source) : std::nullopt;
    };
    std::size_t bytes = 0;
    host.write = [&](const std::string&, const std::vector<std::uint8_t>& made) {
        bytes = made.size();
        if (object != nullptr) object->assign(made.begin(), made.end());
        return true;
    };
    host.generators_16.optimizing = [](cb::build::codegen16::Function& f) { return cb::build::codegen16::generate(f); };
    host.generators_32.optimizing = [](cb::build::codegen16::Function& f) { return cb::build::codegen32::generate(f); };
    host.generators_32.whole = [](cb::build::codegen32::whole::Function& f) {
        return cb::build::codegen32::whole::generate(f);
    };
    host.cpp = [](Unit& unit, const std::string& path) { return make_cpp_parts(unit, path); };
    const bool is_16 = version < 900;
    std::vector<std::string> arguments{"/c", optimizing, "a.cpp"};
    if (!is_16) arguments.insert(arguments.begin(), "/GX");
    CommandLine line = CommandLine::parse(arguments, is_16 ? Machine::Bits16 : Machine::Bits32, host.read);
    line.target.version = version;
    const Compiled done = compile(line, host);
    return bytes == 0 ? "nothing written: " + done.out : done.out;
}

// `int (*)(int* const)` and `int (*)(int*)` are one type, and go together without a word; the linker's names are Microsoft's, which tell them apart.
CB_TEST("front.cplusplus.lowering.a_parameters_own_const_in_a_function_pointer_is_in_the_name", [] {
    const std::string types = "typedef int (*K)(int* const); typedef int (*P)(int*); struct S { int a; ~S(); static K s; void m(K); };\n";
    const auto names = [&](const std::string& source, int version = 1000) {
        const Reading r(types + source, target_of(version));
        const LinkerNames writer(r.unit);
        std::string out = r.said();
        for (const char* const name : {"a", "b", "c", "d"}) {
            const Declaration* const d = r.unit.file_scope->find(const_cast<Arena&>(r.unit.arena).name(name));
            if (const auto* const f = as<FunctionDeclaration>(d)) out += writer.of(*f) + " ";
            if (const auto* const v = as<VariableDeclaration>(d)) out += writer.of(*v) + " ";
        }
        return out;
    };
    for (const int version : {900, 1000}) {
        CB_CHECK_EQ(names("void a(K) {} void b(P x, K y, K z) {} K c; const K d = 0;", version),
                    "?a@@YAXP6AHQAH@Z@Z ?b@@YAXP6AHPAH@ZP6AHQAH@Z3@Z ?c@@3P6AHQAH@ZA ?d@@3Q6AHQAH@ZA ");
        CB_CHECK_EQ(names("void a(void (*)(int*, int* const, int[3])) {} K* b(K*, P*); void c(int (*)(K), int (*)(P), int (*)(const K));", version),
                    "?a@@YAXP6AXPAHQAHQAH@Z@Z ?b@@YAPAP6AHQAH@ZPAP6AH0@ZPAP6AHPAH@Z@Z ?c@@YAXP6AHP6AHQAH@Z@ZP6AHP6AHPAH@Z@ZP6AHQ6AH0@Z@Z@Z ");
        // The words of the last declaration count.
        CB_CHECK_EQ(names("void a(int*); void a(int* const) {} void b(int* const); void b(int*) {}", version), "?a@@YAXQAH@Z ?b@@YAXPAH@Z ");
        CB_CHECK_EQ(names("template <class T> struct V { T t; }; void a(V<K>*, V<P>*);", version), "?a@@YAXPAU?$V@P6AHQAH@Z@@PAU?$V@P6AHPAH@Z@@@Z ");
    }
    CB_CHECK_EQ(names("void a(K, int (S::*)(const int, int* const));", 800), "?a@@YAXP6AHQAH@ZP8S@@CHH0@Z@Z ");
    // Two types, but where something is declared again.
    const std::string there = "int f(int* const); int g(int*); void u(K); void w(K) {} void w(P) {} extern K v; extern P v; K r(); P r(); ";
    for (const int version : {800, 900, 1000}) {
        CB_CHECK_EQ(names(there + "void t(K k, P p) { k = f; p = g; w(k); w(p); w(f); w(g); k = (K)p; k = 0; if (k == f) u(k); }", version), "");
        for (const char* const wrong : {"k = p;", "p = k;", "k = g;", "p = f;", "u(p);", "K& a = p;", "if (k == p) k = 0;"})
            CB_CHECK(names(there + "void t(K k, P p) { " + wrong + " }", version).find("error") != std::string::npos);
        // (4.0 does not look behind a second pointer)
        CB_CHECK_EQ(names("void t(P p) { K* q = &p; }", version).empty(), version >= 1000);
        CB_CHECK_EQ(names("void t(int (*k)(int[]), P p) { k = p; p = k; }", version), "");
    }
});

// (measured with 1.52c, 2.0 and 4.0, which say nothing of it)
CB_TEST("front.cplusplus.lowering.a_virtual_function_is_overridden_by_one_written_alike", [] {
    const std::string source = "struct V { virtual void a(const int); virtual void b(int* const); virtual void c(int (*)(int* const)); virtual void d(int[]);\n"
                               " virtual void e(const int*); virtual void f(int); virtual void g(int* const); virtual void h(int[]); };\n"
                               "struct W : V { void a(int); void b(int*); void c(int (*)(int*)); void d(int*); void e(const int*); void f(register int); void g(int* const p); void h(int p[]); };";
    for (const int version : {800, 900, 1000}) {
        const Reading r(source, target_of(version));
        CB_CHECK_EQ(r.said(), "");
        const auto* const w = as<ClassDeclaration>(r.unit.file_scope->find(const_cast<Arena&>(r.unit.arena).name("W")));
        CB_CHECK(w != nullptr);
        std::string taken;
        for (const Declaration* const d : w->in_order)
            if (const auto* const f = as<FunctionDeclaration>(d); f != nullptr && f->overrides != nullptr) taken += *f->name;
        CB_CHECK_EQ(taken, "efgh");
    }
});

// Two bodies whose pointers differ in their own const are two functions, and no call can tell them apart.
CB_TEST("front.cplusplus.lowering.a_pointers_own_const_makes_a_function_of_its_own", [] {
    for (const int version : {800, 900, 1000}) {
        const Reading r("void d(int*) {} void d(int* const) {} struct C { int m(int*) { return 1; } int m(int* const) { return 2; } };\n"
                        "void e(int* const p); void e(int* p) { *p = 1; } void g(int* p) { e(p); }", target_of(version), true);
        const LinkerNames writer(r.unit);
        CB_CHECK_EQ(r.said(), "");
        std::vector<std::string> names;
        for (const ValueDeclaration* const d : r.unit.defined)
            if (const auto* const f = as<FunctionDeclaration>(d); f != nullptr && *f->name == "d") names.push_back(writer.of(*f));
        CB_CHECK_EQ(names.size(), std::size_t{2});
        CB_CHECK(names.front() != names.back());
        CB_CHECK_EQ(Reading("void d(int*) {} void d(int* const) {} void g(int* p) { d(p); }", target_of(version)).said().empty(), false);
        CB_CHECK(Reading("void d(int*) {} void d(int*) {}", target_of(version)).said().find("C2084") != std::string::npos);
    }
});

// Names of a namespace that only a block has.
CB_TEST("front.cplusplus.lowering.using_inside_a_function", [] {
    const std::string spaces = "namespace N { int a; int f(int); struct S { int x; }; namespace M { int m; } } short a;\n";
    for (const char* const body : {"using namespace N; S s; s.x = f(1); return s.x + a;", "using N::a; using N::f; return f(a) + ::a;", "using namespace N; using namespace M; return m;",
                                   "namespace Q = N::M; return Q::m;", "if (a) using namespace N; return a;", "for (int i = 0; i < 2; i++) { using N::a; a = i; } return a;"})
        CB_CHECK_EQ(Reading(spaces + "int g() { " + body + " }", target_of(1000), true).said(), "");
    const Reading r(spaces + "int g() { using namespace N; return a; } int h() { { using N::a; } return a; }", target_of(1000), true);
    CB_CHECK_EQ(r.said(), "");
    // (N::a is an int, the other one has to become one)
    CB_CHECK_EQ(made(r, "?g@@YAHXZ"), "{ ; return (value a); }");
    CB_CHECK_EQ(made(r, "?h@@YAHXZ"), "{ { ; } return (as 'int' (value a)); }");
    CB_CHECK(Reading(spaces + "int g() { { using N::f; } return f(2); }", target_of(1000)).said().find("C2065") != std::string::npos);
    CB_CHECK(Reading(spaces + "int g() { int a = 5; using N::a; return a; }", target_of(1000)).said().find("C2874") != std::string::npos);
});

// What is written outside the class is made in another file; what is in it is made here, as always.
CB_TEST("front.cplusplus.lowering.the_members_of_an_extern_template_class_are_elsewhere", [] {
    const std::string source = "template <class T> class V { public: T* b; V() {} T get() const; T in() const { return *b; } virtual void f(); static int s; };\n"
                               "template <class T> T V<T>::get() const { return *b; } template <class T> void V<T>::f() {} template <class T> int V<T>::s = 3;\n";
    for (const int version : {900, 1000}) {
        const auto defined = [&](const std::string& more) {
            const Reading r(source + more, target_of(version), true);
            const LinkerNames writer(r.unit);
            std::vector<std::string> names;
            for (const ValueDeclaration* const d : r.unit.defined) {
                if (const auto* const f = as<FunctionDeclaration>(d)) names.push_back(writer.of(*f));
                else if (const auto* const v = as<VariableDeclaration>(d); v != nullptr && v->name != nullptr && *v->name == "s") names.push_back("s");
            }
            std::ranges::sort(names);
            std::string all;
            if (r.said().find(" error ") != std::string::npos) all += r.said();
            for (const std::string& name : names) all += name + " ";
            return all;
        };
        const std::string use = " int g() { V<char> v; v.f(); return v.get() + v.in() + V<char>::s; }";
        CB_CHECK_EQ(defined("extern template class V<char>;" + use), "??0?$V@D@@QAE@XZ ?g@@YAHXZ ?in@?$V@D@@QBEDXZ ");
        CB_CHECK_EQ(defined("template V<char>;"), "??0?$V@D@@QAE@XZ ?f@?$V@D@@UAEXXZ ?get@?$V@D@@QBEDXZ ?in@?$V@D@@QBEDXZ s ");
        CB_CHECK(defined("extern template class V<char>; template class V<char>;").find("C2949") != std::string::npos);
    }
});

// (as 2.0 and 4.0 write them)
CB_TEST("front.cplusplus.lowering.an_instance_of_a_function_template_has_a_plain_name", [] {
    for (const int version : {900, 1000}) {
        const Reading r("template <class T> struct V { T a; }; template <class T> T top(T a, T b) { return a > b ? a : b; }\n"
                        "template <class T> int of(const V<T>& v) { static T kept; return kept; }\n"
                        "int a(V<char>& v) { return top(1, 2) + of(v); }\n", target_of(version), true);
        const LinkerNames writer(r.unit);
        CB_CHECK_EQ(r.said(), "");
        std::vector<std::string> names;
        for (const ValueDeclaration* const d : r.unit.defined)
            if (const auto* const f = as<FunctionDeclaration>(d)) names.push_back(writer.of(*f));
        std::ranges::sort(names);
        std::string all;
        for (const std::string& name : names) all += name + " ";
        CB_CHECK_EQ(all, "?a@@YAHAAU?$V@D@@@Z ?of@@YAHABU?$V@D@@@Z ?top@@YAHHH@Z ");
    }
});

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
    CB_CHECK_EQ(made(r, "?call@@YAXXZ"),
                "{ (call put (argument $T2 (call give (value $T2) 5)) (as 'const int *' (, (= $T3 7) (& $T3)))); }");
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

// (the object files of 1.52c and these were linked both ways and gave the same, in all memory models)
CB_TEST("front_cplusplus_lowering.pointers_to_members_as_results_in_16_bits", [] {
    const std::string classes = "struct S { int a; }; struct T { int t; }; struct M : S, T { int h(int); }; "
                                "struct V : virtual S { int k(int); }; typedef int (M::*Two)(int); typedef int (V::*Three)(int); "
                                "struct P { Two m(int); Three _cdecl c(int); static Three s(int); Three v(int, ...); }; ";
    // Whether the function has a parameter for the place of its result, and where.
    const auto parameters = [&](const std::string& declared) {
        const Reading r(classes + declared + " { return 0; }", target_of(800), true);
        CB_CHECK_EQ(r.said(), "");
        std::string names;
        for (const ValueDeclaration* const d : r.unit.defined)
            if (const auto* const f = as<FunctionDeclaration>(d))
                for (const ParameterDeclaration* const p : f->parameters) names += (p->name != nullptr ? *p->name : "?") + " ";
        return names;
    };
    for (const char* const declared : {"Two _cdecl f(int n)", "Three _cdecl f(int n)", "Three _pascal f(int n)", "Two _fastcall f(int n)", "Three P::s(int n)"})
        CB_CHECK_EQ(parameters(declared), "n ");
    CB_CHECK_EQ(parameters("Three P::c(int n)"), "this n ");
    CB_CHECK_EQ(parameters("Three P::v(int n, ...)"), "this n ");
    CB_CHECK_EQ(parameters("Two P::m(int n)"), "n $result this ");
    const std::string all = classes + "Two _cdecl a(int n) { return n ? &M::h : 0; } Three _cdecl b(int n) { return n ? &V::k : 0; } "
                                      "Two P::m(int n) { return n ? &M::h : 0; } Three P::c(int n) { return n ? &V::k : 0; }\n"
                                      "struct D { ~D(); }; Three _cdecl late(int n) { D d; return n ? &V::k : 0; } "
                                      "int use(P* p, M* m, V* v) { a(1); b(1); p->m(1); p->c(1); Two t = p->m(2); Three u = p->c(3); return (m->*a(4))(5) + (v->*b(6))(7) + (m->*t)(8) + (v->*u)(9); }\n";
    for (const char* const optimizing : {"/Od", "/Os", "/Ox"}) CB_CHECK_EQ(through_the_generators(all.c_str(), 800, nullptr, optimizing), "a.cpp\n");
});

// (as with 1.52c: this is pushed last, with a place for a pointer to a member before it, and the others are in AX and DX alone)
CB_TEST("front_cplusplus_lowering.fastcall_member_functions_in_16_bits", [] {
    const std::string classes = "struct R { int a, b, c; }; struct S { int s; }; struct V : virtual S { int k(int); }; typedef int (V::*Three)(int); "
                                "struct P { int a; _fastcall P(int); int _fastcall m(int, char*); virtual int _fastcall v(int, int, int); static int _fastcall s(int, int); R _fastcall r(int); "
                                "Three _fastcall t(int); }; ";
    // The parameters' names, and how many of the last ones are on the stack.
    const auto parameters = [&](const std::string& declared) {
        const Reading r(classes + declared, target_of(800), true);
        CB_CHECK_EQ(r.said(), "");
        std::string out;
        for (const ValueDeclaration* const d : r.unit.defined)
            if (const auto* const f = as<FunctionDeclaration>(d)) {
                for (const ParameterDeclaration* const p : f->parameters) out += *p->name + " ";
                out += std::to_string(f->function_type()->last_on_stack);
            }
        return out;
    };
    CB_CHECK_EQ(parameters("int P::m(int n, char* p) { return n; }"), "n p this 1");
    CB_CHECK_EQ(parameters("int P::s(int n, int m) { return n; }"), "n m 0");
    CB_CHECK_EQ(parameters("int _fastcall usual(int n, int m) { return n; }"), "n m 0");
    CB_CHECK_EQ(parameters("R P::r(int n) { R r; return r; }"), "$result n this 1");
    CB_CHECK_EQ(parameters("Three P::t(int n) { return 0; }"), "n $result this 2");
    CB_CHECK_EQ(parameters("struct D { int _fastcall d(int, ...); }; int D::d(int n, ...) { return n; }"), "this n 0");
    CB_CHECK_EQ(parameters("struct D { int _pascal d(int, ...); }; int D::d(int n, ...) { return n; }"), "this n 0");
    const std::string all = classes + "P::P(int n) { a = n; } int P::m(int n, char* p) { return a + n + *p; } int P::v(int x, int y, int z) { return a + x + y + z; } "
                                      "int use(P* p, char* q) { P b(1); int (_fastcall P::*g)(int, int, int) = &P::v; return p->m(1, q) + p->v(1, 2, 3) + (p->*g)(4, 5, 6) + P::s(7, 8) + b.a; }\n";
    for (const char* const optimizing : {"/Od", "/Os", "/Ox"}) CB_CHECK_EQ(through_the_generators(all.c_str(), 800, nullptr, optimizing), "a.cpp\n");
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

CB_TEST("front_cplusplus_lowering.a_copy_constructor_is_known_after_its_body_was_made", [] {
    const Reading r("struct V { int v; V(int); V(const V&); }; struct W { V v; W(int); }; "
                    "V::V(const V& o) : v(o.v + 1) {} W f(W& w) { return w; }",
                    target_of(1000), true);
    CB_CHECK_EQ(made(r, "?f@@YA?AUW@@AAU1@@Z"),
                "{ (call {constructor} (value $result) (as 'const struct W *' (value w))); return (value $result); }");
});

CB_TEST("front_cplusplus_lowering.a_static_of_an_inline_function_stands_once", [] {
    const Reading r("inline int once(int k) { static int n = 100; return n += k; } int f() { return once(1); }",
                    target_of(1000), true);
    int count = 0;
    for (const ValueDeclaration* const d : r.unit.defined)
        if (as<VariableDeclaration>(d) != nullptr) {
            ++count;
            CB_CHECK_EQ(*d->link_name, "?n@?1??once@@YAHH@Z@4HA");
            CB_CHECK(d->attributes.is_common);
        }
    CB_CHECK_EQ(count, 1);
});

CB_TEST("front_cplusplus_lowering.extern_c_without_braces_only_declares", [] {
    const Reading r("extern \"C\" int there; extern \"C\" { int here; } extern \"C\" int also = 2; "
                    "int f() { return there + here; }",
                    target_of(1000), true);
    CB_CHECK_EQ(made(r, "_there"), "(there is none)");
    CB_CHECK_EQ(made(r, "_here"), "");
    CB_CHECK_EQ(made(r, "_also"), "2");
});

CB_TEST("front_cplusplus_lowering.pointers_to_members_with_virtual_bases_are_results", [] {
    for (const int version : {800, 900, 1000})
        CB_CHECK_EQ(through_the_generators("struct V { int v; }; struct A : virtual V { int a; int h(int); }; "
                                           "int (A::*pick(int k))(int) { return k ? &A::h : 0; } "
                                           "int A::*data(int k) { return k ? &A::a : 0; } "
                                           "int f(A& a) { return (a.*pick(1))(5) + a.*data(1); }",
                                           version),
                    "a.cpp\n");
});

CB_TEST("front_cplusplus_lowering.the_locator_stands_before_the_table", [] {
    const auto word = [](Target t) {
        const Reading r("struct A { virtual int f(); }; int A::f() { return 1; } void g() { A a; }", t, true);
        for (const ValueDeclaration* const d : r.unit.defined)
            if (const auto* const v = as<VariableDeclaration>(d); v != nullptr && *v->link_name == "??_7A@@6B@")
                return v->before != nullptr ? text_of(v->before) : std::string("nothing");
        return std::string("no table");
    };
    Target t = target_of(1000);
    CB_CHECK_EQ(word(t), "nothing");
    t.type_information = true;
    CB_CHECK_EQ(word(t), "(& ??_R4A@@6B@)");
});

CB_TEST("front_cplusplus_lowering.a_return_out_of_two_handlers_gives_its_value_once", [] {
    CB_CHECK_EQ(through_the_generators("int f(int a) { try { throw a; } catch (int&) { try { throw; } catch (int g) { "
                                       "return g; } } return 0; }",
                                       1000),
                "a.cpp\n");
});

CB_TEST("front_cplusplus_lowering.the_new_nobody_declared_is_always_cdecl", [] {
    Target t = target_of(1000);
    t.convention = Convention::Stdcall;
    const Reading r("int* f() { return new int; } void g(int* p) { delete p; }", t, true);
    std::string names;
    for (const char* const name : {"operator new", "operator delete"})
        for (const Declaration* const d : r.unit.file_scope->all())
            if (const auto* const f = as<FunctionDeclaration>(d); f != nullptr && *f->name == name)
                names += *f->link_name + " ";
    CB_CHECK_EQ(names, "??2@YAPAXI@Z ??3@YAXPAX@Z ");
});

CB_TEST("front_cplusplus_lowering.a_thunk_with_an_ellipsis_leaves_the_arguments_where_they_are", [] {
    const char* const source =
        "struct A { int a; virtual int f(int n, ...); }; struct B { int b; virtual int f(int n, ...); };\n"
        "struct C : A, B { int f(int n, ...); }; int C::f(int n, ...) { return n; } C c;\n"
        "struct D : virtual A { D(); int f(int n, ...); }; D::D() {} int D::f(int n, ...) { return n; }";
    const Reading r(source, target_of(1000), true);
    CB_CHECK_EQ(r.said(), "");
    const std::string moved = made(r, "?f@C@@W7AAHHZZ"), found = made(r, "?f@D@@$4PPPPPPPM@A@AAHHZZ");
    CB_CHECK(moved.find("sub dword ptr [esp+4], 8; jmp target;") != std::string::npos);
    CB_CHECK(
        found.find("mov ecx, dword ptr [esp+4]; sub ecx, dword ptr [ecx-4]; mov dword ptr [esp+4], ecx; jmp target;") !=
        std::string::npos);
    for (const int version : {800, 900, 1000}) CB_CHECK_EQ(through_the_generators(source, version), "a.cpp\n");
});

CB_TEST("front_cplusplus.lowering.pragma_init_seg", [] {
    // The segments the addresses of the functions stand in that make a and b, one after the other.
    const auto segments = [](int version, const std::string& where) {
        Reading r("struct A { A(); int k; }; A a;\n#pragma init_seg(" + where + ")\nA b;\n", target_of(version), true);
        std::string all;
        for (const ValueDeclaration* const d : r.unit.defined)
            if (d->kind == DeclarationKind::Variable && d->segment != nullptr) all += *d->segment + " ";
        return all;
    };
    // (in 16 bits one function makes both, in their order)
    CB_CHECK_EQ(segments(800, "lib"), "XIFL ");
    CB_CHECK_EQ(segments(800, "compiler"), "XIFM ");
    CB_CHECK_EQ(segments(900, "lib"), ".CRT$XCL .CRT$XCL ");
    CB_CHECK_EQ(segments(1000, "compiler"), ".CRT$XCU .CRT$XCC ");
    CB_CHECK_EQ(segments(1000, "\"MINE\""), ".CRT$XCU MINE ");
    CB_CHECK_EQ(Reading("#pragma init_seg(compiler)\n#pragma init_seg(lib)\n", target_of(900)).numbers(), "4074 2356");
});

CB_TEST("front_cplusplus.lowering.arrays_with_exceptions", [] {
    // With /GX the library makes and destroys all elements: only it can go on when one of the calls throws.
    const char* const source =
        "struct A { A(); ~A(); }; A* f() { return new A[3]; } void g(A* a) { delete[] a; } A all[2];\n";
    for (const int version : {900, 1000}) {
        std::string object;
        CB_CHECK_EQ(through_the_generators(source, version, &object), "a.cpp\n");
        for (const char* const name : {"??_L@YGXPAXIHP6EX0@Z1@Z", "??_M@YGXPAXIHP6EX0@Z@Z", "_atexit"})
            CB_CHECK(object.find(name) != std::string::npos);
        const Reading r(source, with_exceptions(version), true);
        CB_CHECK_EQ(made(r, "??_L@YGXPAXIHP6EX0@Z1@Z"), "(there is none)");
        CB_CHECK_EQ(made(r, "??_M@YGXPAXIHP6EX0@Z@Z"), "(there is none)");
        const Reading without(source, target_of(version), true);
        CB_CHECK(made(without, "??_H@YGXPAXIHP6EX0@Z@Z") != "(there is none)");
        CB_CHECK(made(without, "??_I@YGXPAXIHP6EX0@Z@Z") != "(there is none)");
        // What goes when a constructor throws are whole objects, with their virtual bases.
        const Reading whole("struct V { ~V(); }; struct B : virtual V { B(); ~B(); }; B* f() { return new B[2]; }\n",
                            with_exceptions(version), true);
        CB_CHECK(made(whole, "??_DB@@QAEXXZ") != "(there is none)");
    }
});

// setjmp is told the state and the function's table, or that there is nothing to tell; in a function with __try it is
// told later, as in C (returns_twice.cpp).
CB_TEST("front_cplusplus.lowering.setjmp_is_told_the_state", [] {
    const std::string head = "extern \"C\" int __cdecl _setjmp(int*); struct A { A(); ~A(); }; int b[16]; void g();\n";
    const auto calls = [&](const std::string& body, int version) {
        const std::string text = made(Reading(head + "int f() { " + body + " }\n", with_exceptions(version), true), "?f@@YAHXZ");
        return std::pair(text.find("_setjmp3") != std::string::npos, text.find("CxxLongjmpUnwind") != std::string::npos);
    };
    for (const int version : {900, 1000}) {
        CB_CHECK(calls("A a; A c; return _setjmp(b);", version) == std::pair(true, true));
        CB_CHECK(calls("return _setjmp(b);", version) == std::pair(true, false));
        CB_CHECK(calls("__try { return _setjmp(b); } __except (1) { return 2; }", version) == std::pair(false, false));
    }
    CB_CHECK(calls("return _setjmp(b);", 800) == std::pair(false, false));
});

// 16 bits: what is declared in extern "C" gives a record back as C does, without a place its caller names (as cl 1.52c), and so does what a pointer
// of such a type calls. A class whose copies are more than bytes keeps its place.
CB_TEST("front_cplusplus.lowering.records_of_c_functions", [] {
    const std::string head = "struct R { int a, b, c; R() {} int sum() const; }; struct O { int a; O(); O(const O&); ~O(); }; extern R kept;\n";
    const auto has_place = [&](const std::string& source, const char* name, int version = 800) {
        return made(Reading(head + source, target_of(version), true), name).find("$result") != std::string::npos;
    };
    CB_CHECK(!has_place("extern \"C\" R f() { return kept; }", "_f"));
    CB_CHECK(!has_place("extern \"C\" R f(); R f() { return kept; }", "_f"));
    CB_CHECK(has_place("R f() { return kept; }", "?f@@YA?AUR@@XZ"));
    CB_CHECK(has_place("extern \"C\" O f() { return O(); }", "_f"));
    CB_CHECK(has_place("extern \"C\" R f() { return kept; }", "_f", 900));       // (32 bits: C has a place for it too)
    // The pointer's type says how it is called. One of the other kind is taken, as by cl, but not in silence: the call finds its arguments elsewhere.
    const auto warns = [&](const std::string& source) {
        const Reading r(head + source, target_of(800), true);
        CB_CHECK_EQ(r.unit.diagnostics.errors(), 0u);
        return std::ranges::any_of(r.unit.diagnostics.all(), [](const Diagnostic& d) { return d.number == 4191; });
    };
    CB_CHECK(!warns("extern \"C\" { R f(); typedef R (*Way)(); } Way w = f;"));
    CB_CHECK(warns("extern \"C\" R f(); R (*w)() = f;"));
    CB_CHECK(warns("R f(); extern \"C\" void g(R (*w)()); void h() { g(f); }"));
    CB_CHECK(warns("extern \"C\" R f(); R f(int); R (*w)() = f;"));
    CB_CHECK(warns("extern \"C\" R f(); R (&w)() = f;"));
    CB_CHECK(!warns("extern \"C\" O f(); O (*w)() = f;"));
    CB_CHECK(!warns("extern \"C\" int f(); int (*w)() = f;"));
});

CB_TEST("front_cplusplus.lowering.functions_apart_in_32_bits", [] {
    // Of a function the linker gets by itself no other object may have one of the same name; of an inline one it takes
    // any. The table that says what a function destroys goes with it, whatever its kind.
    const char* const plain = "static int s(int a) { return a + 2; }\nint f(int a) { return s(a) * s(3); }\n"
                              "inline int i(int a) { return a; }\nint (*g())(int) { return i; }\n";
    const char* const with_tables = "struct A { A(); ~A(); };\nvoid g();\nvoid f() { A a; g(); }\n"
                                    "inline void i() { A a; g(); }\nvoid h() { i(); }\n";
    const auto selections = [](const char* source, const char* optimizing) {
        std::string b;
        CB_CHECK_EQ(through_the_generators(source, 900, &b, optimizing), "a.cpp\n");
        const auto byte = [&](std::size_t at) {
            return static_cast<std::size_t>(static_cast<unsigned char>(b.at(at)));
        };
        const auto dword = [&](std::size_t at) {
            return byte(at) | byte(at + 1) << 8 | byte(at + 2) << 16 | byte(at + 3) << 24;
        };
        constexpr std::size_t kHeader = 20, kSection = 40, kMarks = 36, kComdat = 0x1000;
        constexpr std::size_t kSymbol = 18, kPlace = 12, kStorage = 16, kMore = 17, kSelection = 14, kStatic = 3;
        std::string all;
        for (std::size_t i = 0, table = dword(8); i < dword(12); i += 1 + byte(table + i * kSymbol + kMore)) {
            const std::size_t at = table + i * kSymbol, section = byte(at + kPlace);
            if (b.compare(at, 8, ".debug$F") == 0) continue;      // (the record of its frame, for a debugger)
            if (byte(at + kStorage) != kStatic || byte(at + kMore) != 1 || section == 0 || section > byte(2)) continue;
            if ((dword(kHeader + (section - 1) * kSection + kMarks) & kComdat) != 0)
                all += std::to_string(byte(at + kSymbol + kSelection));
        }
        std::ranges::sort(all);
        return all;
    };
    CB_CHECK_EQ(selections(plain, "/O1"), "1112");
    CB_CHECK_EQ(selections(plain, "/Gy"), "1112");
    CB_CHECK_EQ(selections(plain, "/Ox"), "2");
    CB_CHECK_EQ(selections(with_tables, "/O1"), "11255");
    CB_CHECK_EQ(selections(with_tables, "/Ox"), "25");
});

CB_TEST("front_cplusplus.lowering.segment_names_in_two_texts", [] {
    // Two texts beside each other are one name; behind a comma stands the segment's class.
    const auto segments = [](const std::string& names) {
        Reading r("#pragma code_seg(" + names + ")\nvoid f() {}\n#pragma data_seg(" + names + ")\nint n = 1;\n",
                  target_of(900), true);
        std::string all;
        for (const ValueDeclaration* const d : r.unit.defined)
            if (d->segment != nullptr) all += *d->segment + " ";
        return all;
    };
    CB_CHECK_EQ(segments("\".text$\" \"MY_INIT\""), ".text$MY_INIT .text$MY_INIT ");
    CB_CHECK_EQ(segments("\"MINE\", \"CODE\""), "MINE MINE ");
    CB_CHECK_EQ(segments(""), "");
});

CB_TEST("front_cplusplus.lowering.destroyed_without_constructor", [] {
    // A class with a destructor and no constructor: its objects are destroyed all the same.
    const std::string source = "struct D { int n; ~D(); }; void f();\n"
                               "void none() { D a; f(); }\n"
                               "void list() { D a = { 5 }; f(); }\n"
                               "struct H { D d; H(); }; H::H() { f(); }\n";
    for (const bool exceptions : {false, true}) {
        Reading r(source, exceptions ? with_exceptions(1000) : target_of(1000), true);
        CB_CHECK_EQ(r.numbers(), "");
        CB_CHECK(made(r, "?none@@YAXXZ").find("{destructor}") != std::string::npos);
        const std::string list = made(r, "?list@@YAXXZ");
        CB_CHECK(list.find("{destructor}") != std::string::npos);
        CB_CHECK(list.find('5') != std::string::npos);
    }
    const Reading r(source, with_exceptions(900), true);
    for (const ValueDeclaration* const d : r.unit.defined)
        if (d->link_name != nullptr && *d->link_name == "??0H@@QAE@XZ")
            CB_CHECK(static_cast<const FunctionDeclaration*>(d)->frame != nullptr);
});

CB_TEST("front_cplusplus.lowering.two_kinds_of_exceptions", [] {
    const auto numbers = [](const std::string& body, int version = 900) {
        return Reading("void f(); struct A { A(); ~A(); };\n" + body, with_exceptions(version), true).numbers();
    };
    CB_CHECK_EQ(numbers("void g() { A a; __try { f(); } __finally { } }"), "2712");
    CB_CHECK_EQ(numbers("void g() { try { f(); } catch (int) { } __try { f(); } __finally { } }"), "2713 2712");
    CB_CHECK_EQ(numbers("void g() { __try { f(); } __finally { } try { f(); } catch (int) { } }"), "2713");
    const std::string made = "A* g() { __try { f(); } __finally { } return new A; }";
    CB_CHECK_EQ(numbers(made), "");
    CB_CHECK_EQ(numbers(made, 1000), "2712");
});

CB_TEST("front_cplusplus.lowering.member_pointer_in_its_class", [] {
    // The base lies behind the table's pointer, which would make the pointer two words, had none been a member before.
    for (const int version : {900, 1000}) {
        const std::string source = "struct A { int a; }; struct B : A { int (B::*h)(); virtual int v(); };\n"
                                   "int whole = sizeof(B), one = sizeof(int (B::*)());\n";
        const Reading r(source, target_of(version), true);
        CB_CHECK_EQ(made(r, "?whole@@3HA"), "12");
        CB_CHECK_EQ(made(r, "?one@@3HA"), "4");
    }
});

CB_TEST("front_cplusplus.lowering.a_template_in_its_own_class", [] {
    // Its name with the arguments behind it, for a result, a parameter, a member and another of the same template.
    const Reading r(
        "template<class I> struct P { I* p; P<I>* next; P(I* q = 0) : p(q) {} P(const P<I>& o) : p(o.p) {}\n"
        "  P<I>& operator=(I* q) { p = q; return *this; } P<char>* other; int twice(P<I> o); };\n"
        "template<class I> int P<I>::twice(P<I> o) { return 2; }\n"
        "P<int> a, b; void f(int* q) { a = q; a.next = &b; a.twice(b); }\n",
        target_of(1000), true);
    CB_CHECK_EQ(Reading("template<class I> struct P { P<I>(int k); P<I>(const P<I>& o) {} ~P<I>(); };\n"
                        "template<class I> P<I>::P(int k) {} P<char> a(1), b = a;\n")
                    .said(),
                "");
    CB_CHECK_EQ(r.said(), "");
    CB_CHECK(made(r, "?f@@YAXPAH@Z").find("operator =") != std::string::npos);
});

CB_TEST("front_cplusplus.lowering.run_time_types_by_a_virtual_base", [] {
    // The only pointer to a table lies in the virtual base: the library gets that one.
    const Reading r(
        "struct A { virtual ~A(); }; struct D : virtual A { int d; }; struct E : D { int e; };\n"
        "E* down(D* d) { return dynamic_cast<E*>(d); } void* whole(D* d) { return dynamic_cast<void*>(d); }\n"
        "E* plain(A* a) { return dynamic_cast<E*>(a); }\n",
        target_of(1000), true);
    CB_CHECK_EQ(r.said(), "");
    for (const char* const one : {"?down@@YAPAUE@@PAUD@@@Z", "?whole@@YAPAXPAUD@@@Z"})
        CB_CHECK(made(r, one).find("(? ") != std::string::npos);
    CB_CHECK(made(r, "?plain@@YAPAUE@@PAUA@@@Z").find("(? ") == std::string::npos);
});

CB_TEST("front_cplusplus.lowering.caught_without_unwinding", [] {
    // Without /GX what is thrown is caught all the same. Only a function with a try has tables then.
    for (const int version : {900, 1000}) {
        const Reading r("struct A { ~A(); }; void f();\nvoid passes() { A a; f(); }\n"
                        "int catches() {\n try { A a; f(); } catch (int) { return 1; } return 0; }\n",
                        target_of(version), true);
        CB_CHECK_EQ(r.said(), "a.cpp(4) : warning C4530: C++ exception handler used, but unwind semantics are not "
                              "enabled. Specify -GX");
        for (const ValueDeclaration* const d : r.unit.defined) {
            if (d->link_name == nullptr || d->kind != DeclarationKind::Function) continue;
            const CppFrame* const frame = static_cast<const FunctionDeclaration*>(d)->frame;
            if (*d->link_name == "?passes@@YAXXZ") CB_CHECK(frame == nullptr);
            if (*d->link_name == "?catches@@YAHXZ") {
                CB_CHECK(frame != nullptr);
                if (frame == nullptr) continue;
                CB_CHECK_EQ(frame->handlers.size(), std::size_t{1});
                CB_CHECK_EQ(frame->cleanups.size(), std::size_t{0});
            }
        }
    }
});

CB_TEST("front_cplusplus.lowering.structs_without_names_in_each_other", [] {
    // Members of a struct without a name, in a union without a name, are the class's own: found, and given values.
    const std::string source =
        "struct F { int a; union { int v; struct { int s, t; }; }; F(int k); }; F::F(int k) : s(k), t(9) { }\n"
        "int whole = sizeof(F); int f(F* p) { return p->t; }\n";
    for (const int version : {800, 900, 1000}) {
        const Reading r(source, target_of(version), true);
        CB_CHECK_EQ(r.said(), "");
        CB_CHECK(made(r, "?f@@YAHPAUF@@@Z").find("t") != std::string::npos);
        if (version != 800) CB_CHECK(made(r, "??0F@@QAE@H@Z").find('9') != std::string::npos);
    }
    CB_CHECK_EQ(Reading("class F { union { int v; struct { int s; }; }; }; int f(F* p) { return p->s; }").numbers(),
                "2248");
});

CB_TEST("front_cplusplus.addresses_as_numbers_in_lists", [] {
    const auto numbers = [](const char* text) { return Reading(text).numbers(); };
    CB_CHECK_EQ(numbers("extern int v; int a[] = { 1, &v }; struct E { int n; }; const E e = { &v };"), "");
    CB_CHECK_EQ(numbers("extern int v; void f() { static int a[] = { &v }; } int* b[] = { 5 };"), "");
    CB_CHECK_EQ(numbers("extern int v; unsigned a[] = { &v };"), "2230");
    CB_CHECK_EQ(numbers("char* a[] = { 5 };"), "2230");
    CB_CHECK_EQ(numbers("extern int v; int a = &v;"), "2440");
    CB_CHECK_EQ(numbers("extern int v; void f() { int a[] = { &v }; }"), "2440");
});

CB_TEST("front_cplusplus.casts_to_private_bases", [] {
    const std::string classes = "class I { public: int i; }; class D : I { }; class E : virtual D { };\n";
    const auto numbers = [&](const char* text) { return Reading(classes + text).numbers(); };
    CB_CHECK_EQ(numbers("I* a(D* d) { return (I*)d; } I& b(D& d) { return (I&)d; } I* c(E* e) { return (I*)e; }"), "");
    CB_CHECK_EQ(numbers("I* a(D* d) { return d; }"), "2243");
});

CB_TEST("front_cplusplus.no_exceptions_in_16_bits", [] {
    const Reading r("void g(); void f() { try { g(); throw 1; } catch (int) { } }", target_of(800));
    CB_CHECK_EQ(r.numbers(), "2290 2290 2290");
});

CB_TEST("front_cplusplus.lowering.places_in_a_union_without_a_name", [] {
    const Reading r("struct G { char x; union { int v; char c; }; G(); }; G::G() : v(5) { }\n"
                    "int G::*w = &G::v; int own = sizeof(G);\n",
                    target_of(900), true);
    CB_CHECK_EQ(r.said(), "");
    CB_CHECK_EQ(made(r, "?w@@3PQG@@HQ1@"), "4");
    CB_CHECK_EQ(made(r, "??0G@@QAE@XZ"), "{ (= (. (. (* (value this)) <unnamed>) v) 5); return (value this); }");
});

CB_TEST("front_cplusplus.lowering.deleting_destructors", [] {
    // In a table stands the function that destroys arrays too. It is made only in a file that makes arrays of the
    // class; elsewhere its name is a weak one, and the function for a single object stands in for it.
    const std::string source = "struct V { int v; V(); virtual ~V(); }; V::V() {}\nvoid gone(V* p) { delete[] p; }\n";
    const auto in_the_table = [](const Reading& r) {
        const auto of = [&](const std::string& name) { return made(r, name) != "(there is none)"; };
        return std::string(of("??_EV@@UAEPAXI@Z") ? "several " : "") + (of("??_GV@@UAEPAXI@Z") ? "single " : "") +
               (made(r, "??_7V@@6B@").find("??_EV@@UAEPAXI@Z") != std::string::npos ? "table" : "");
    };
    CB_CHECK_EQ(in_the_table(Reading(source, target_of(900), true)), "single table");
    // (in an inline function nobody calls, it counts all the same)
    for (const char* const more : {"V* f() { return new V[3]; }", "inline V* f() { return new V[3]; }"})
        CB_CHECK_EQ(in_the_table(Reading(source + more, target_of(900), true)), "several table");
    // One of pointers is no array of the class.
    CB_CHECK_EQ(in_the_table(Reading(source + "V** f() { return new V*[3]; }", target_of(900), true)), "single table");
    // Whoever makes an array makes the function, though the table is another file's.
    const Reading other("struct V { int v; V(); virtual ~V(); }; V* f() { return new V[3]; }", target_of(900), true);
    CB_CHECK(made(other, "??_EV@@UAEPAXI@Z") != "(there is none)");
});

CB_TEST("front_cplusplus.lowering.a_virtual_destructor_called_by_hand", [] {
    // The function in the table is told to give no memory back.
    const Reading r("struct S { virtual ~S(); }; void f(S* s) { s->~S(); }", target_of(900), true);
    CB_CHECK_EQ(r.said(), "");
    const std::string body = made(r, "?f@@YAXPAUS@@@Z");
    CB_CHECK(body.find("(value s) 0'unsigned int')") != std::string::npos);
});

CB_TEST("front_cplusplus.bodies_without_braces", [] {
    // Each is a block: what it declares is unknown behind it, and it counts in the names of static variables.
    const auto numbers = [](const std::string& body) {
        return Reading("int k;\nvoid f() { " + body + " }", target_of(900)).numbers();
    };
    CB_CHECK_EQ(numbers("if (k) for (int i = 0; i < 2; i++); i = 1;"), "2065");
    CB_CHECK_EQ(numbers("int i = 7; if (k) for (int i = 0; i < 2; i++); while (k) int i = 3; i = 1;"), "");
    CB_CHECK_EQ(numbers("for (int i = 0; i < 2; i++); i = 1;"), "");
    for (const int version : {800, 900}) {
        const auto name = [&](const std::string& before) {
            const Reading r("int k; void u(int&); void f() { " + before + " { static int z; u(z); } }",
                            target_of(version), true);
            for (const ValueDeclaration* const d : r.unit.defined)
                if (d->name != nullptr && *d->name == "z" && d->link_name != nullptr) return d->link_name->substr(0, 5);
            return std::string("none");
        };
        CB_CHECK_EQ(name(""), "?z@?2");
        CB_CHECK_EQ(name("if (k) k = 1;"), "?z@?3");
        CB_CHECK_EQ(name("if (k) k = 1; else k = 2;"), "?z@?4");
        CB_CHECK_EQ(name("while (k) if (k) { k--; }"), "?z@?4");
        CB_CHECK_EQ(name("for (;k;) { k--; }"), "?z@?3");
        CB_CHECK_EQ(name("switch (k) case 1: { k = 1; }"), "?z@?4");
    }
});

CB_TEST("front_cplusplus.only_the_prefix_form", [] {
    const std::string source = "struct I { I& operator++(); I& operator--(); }; void f(I& i) { i++; i--; ++i; }";
    CB_CHECK_EQ(Reading(source, target_of(900)).numbers(), "4620 4621");
});

CB_TEST("front_cplusplus.lists_of_what_has_constructors", [] {
    const auto numbers = [](const std::string& source) { return Reading(source, target_of(900)).numbers(); };
    const std::string p = "struct P { int x; P(int); }; ";
    CB_CHECK(numbers(p + "struct Q { int a; P p; }; Q q = { 1, 2 };").find("2552") != std::string::npos);
    CB_CHECK_EQ(numbers("struct G { int x; ~G(); }; struct Q { int a; G g; }; Q q = { 1, { 2 } };"), "");
    // What the list leaves out is constructed, in one go.
    const Reading r("struct A { int n; A(); A(int); }; void f() { A a[6] = { 1, 2 }; }", target_of(900), true);
    CB_CHECK_EQ(r.said(), "");
    CB_CHECK_EQ(made(r, "?f@@YAXXZ"),
                "{ (= (* (as 'struct $B24 *' (& a))) (value $Z24_4)); (call {constructor} (as 'struct A *' (& a)) 1); "
                "(call {constructor} (as 'struct A *' (+ (as 'char *' (& a)) 4)) 2); (call ??_H@YGXPAXIHP6EX0@Z@Z (as "
                "'void *' (as 'struct A *' (+ (as 'char *' (& a)) 8))) 4'unsigned int' 4 (as 'void (*)(void *)' "
                "(address {constructor}))); }");
});

CB_TEST("front_cplusplus.lowering.casts_and_places", [] {
    const std::string classes = "struct B { virtual int f(); }; struct D : B { int f(); };\n"
                                "struct S { unsigned a : 3; int b : 5; int c; }; S& at(S*);\n";
    const auto of = [&](const std::string& f) {
        const Reading r(classes + f, target_of(900), true);
        return r.said() + made(r, r.unit.defined.back()->link_name != nullptr ? *r.unit.defined.back()->link_name : "");
    };
    CB_CHECK_EQ(of("int f(D& d) { return ((B&)d).f(); }"),
                "{ return (call (value (* (value (* (as 'int (***)(struct B *)' (as 'struct B *' (value d))))))) (as "
                "'struct B *' (value d))); }");
    CB_CHECK_EQ(of("int f(D d) { return d.f(); }"), "{ return (call f (& d)); }");
    CB_CHECK_EQ(of("void f(S* s) { (at(s).a += 2) += 1; }"),
                "{ (+= 'unsigned int' (. (* (, (, (= $T1 (call at (value s))) (+= 'unsigned int' (. (* (value $T1)) a) "
                "2'unsigned int')) (value $T1))) a) 1'unsigned int'); }");
    CB_CHECK_EQ(of("int f(S* s, int t) { return t ? s->a : (at(s), s->b); }"),
                "{ return (as 'int' (? (value t) (value (. (* (value s)) a)) (as 'unsigned int' (value (. (* (, (call "
                "at (value s)) (value s))) b))))); }");
});

CB_TEST("front_cplusplus.lowering.far_references_to_near_objects", [] {
    Target medium = target_of(800);
    medium.model = Model::Medium;
    const Reading r("int g(const int _far&); int v; int f() { return g(v); }", medium, true);
    CB_CHECK_EQ(r.said(), "");
    const std::string code = made(r, *r.unit.defined.back()->link_name);
    CB_CHECK(code.find("(as 'const int _far *' (& v))") != std::string::npos);
});

// (cl 1.52c, 2.0 and 4.0 refuse the first one, C2664; the language allows it)
CB_TEST("front_cplusplus.lowering.references_to_functions", [] {
    const auto of = [](const std::string& f) {
        const Reading r("int g(int); int apply(int (&work)(int), int n);\n" + f, target_of(900), true);
        return r.said() + made(r, r.unit.defined.back()->link_name != nullptr ? *r.unit.defined.back()->link_name : "");
    };
    CB_CHECK_EQ(of("int f() { return apply(g, 4); }"), "{ return (call apply (& g) 4); }");
    CB_CHECK_EQ(of("int (&f())(int) { return g; }"), "{ return (& g); }");
});

CB_TEST("front_cplusplus.lowering.arguments_that_are_destroyed_when_another_throws", [] {
    const Reading r("struct T { int n; T(int); ~T(); }; int may(); void take(T, int);\nvoid f() { take(T(1), may()); }",
                    with_exceptions(900), true);
    CB_CHECK_EQ(r.said(), "");
    CB_CHECK_EQ(made(r, "?f@@YAXXZ"),
                "{ (= $T2 0); (state 0); (, (= $T2 0) (call take (argument $T1 (, (, (call {constructor} (value $T1) "
                "1) (= $T2 1)) (= $T2 0))) (call may))); (state -1); }");
    // (with registers the number is worked out behind the object: only then is that the called function's)
    Target registers = with_exceptions(900);
    registers.convention = Convention::Fastcall;
    const Reading fast(
        "struct T { int n; T(int); ~T(); }; int may(); void take(T, int);\nvoid f() { take(T(1), may()); }", registers,
        true);
    CB_CHECK_EQ(fast.said(), "");
    CB_CHECK(made(fast, "?f@@YIXXZ")
                 .find("(argument $T1 (, (call {constructor} (value $T1) 1) (= $T2 1))) (, (= $T3 "
                       "(call may)) (, (= $T2 0) (value $T3)))") != std::string::npos);
    const Reading base("struct T { int n; T(int); ~T(); }; int may(const T&); struct B { B(int); ~B(); };\n"
                       "struct D : B { int k; D(); }; D::D() : B(1), k(may(T(2))) { }",
                       with_exceptions(900), true);
    CB_CHECK_EQ(base.said(), "");
    CB_CHECK_EQ(made(base, "??0D@@QAE@XZ"),
                "{ (call {constructor} (as 'struct B *' (value this)) 1); (state 0); (= $T2 0); (state 1); (, (, (= "
                "$T3 (, (= $T2 0) (= (. (* (value this)) k) (call may (as 'const struct T *' (, (, (call {constructor} "
                "(& $T1) 2) (= $T2 1)) (& $T1))))))) (? (value $T2) (, (= $T2 0) (call {destructor} (& $T1))) (void "
                "0))) (value $T3)); (state 0); (state -1); return (value this); }");
});

CB_TEST("front_cplusplus.lowering.the_object_comes_after_guarded_arguments", [] {
    const Reading r(
        "struct T { int n; T(int); ~T(); }; struct S { void m(T); }; S& self();\nvoid f() { self().m(T(1)); }",
        with_exceptions(900), true);
    CB_CHECK_EQ(r.said(), "");
    const std::string body = made(r, "?f@@YAXXZ");
    // (the object is the first argument, whose turn comes last; behind it the flag says the called function has the
    // other)
    CB_CHECK_EQ(body, "{ (= $T3 0); (state 0); (, (= $T3 0) (call m (, (, (= $T1 (call self)) (= $T3 0)) (value $T1)) "
                      "(argument $T2 (, (call {constructor} (value $T2) 1) (= $T3 1))))); (state -1); }");
});

CB_TEST("front_cplusplus.lowering.a_destructor_called_by_hand_and_virtual_bases", [] {
    const std::string source = "struct V { ~V(); }; struct C : virtual V { ~C(); };\n";
    for (const int version : {800, 900, 1000}) {
        const Reading r(source + "void f(C* p) { p->~C(); }\nvoid g(C* p) { p->C::~C(); }", target_of(version), true);
        CB_CHECK_EQ(r.said(), "");
        std::string both;
        for (const ValueDeclaration* const d : r.unit.defined)
            if (d->name != nullptr && (*d->name == "f" || *d->name == "g")) both += made(r, *d->link_name);
        // (2.0 leaves the virtual bases alone)
        const std::string direct = "{ (call {destructor} (value p)); }";
        const std::string whole =
            version == 800 ? "{ (call ??_DC@@QACXXZ (value p)); }" : "{ (call ??_DC@@QAEXXZ (value p)); }";
        CB_CHECK_EQ(both, (version == 900 ? direct : whole) + direct);
    }
});

CB_TEST("front_cplusplus.lowering.objects_made_among_the_arguments", [] {
    // An object that a constructor makes may know its own address: it is made where the function called finds it.
    const auto call = [](const std::string& members, const std::string& argument) {
        const Reading r("struct M { int k; " + members + " }; int take(int, M); int f(M& a) { return take(1, " +
                            argument + "); }",
                        target_of(800), true);
        CB_CHECK_EQ(r.said(), "");
        return made(r, "?f@@YAHAAUM@@@Z");
    };
    CB_CHECK_EQ(call("M(const M&);", "a"), "{ return (call take 1 (argument $T1 (call {constructor} (as 'const struct "
                                           "M *' (value a)) (value $T1)))); }");
    CB_CHECK_EQ(call("M(int); ~M();", "M(2)"),
                "{ return (call take 1 (argument $T1 (call {constructor} 2 (value $T1)))); }");
    // (bytes are enough)
    CB_CHECK_EQ(call("~M();", "a").find("(argument "), std::string::npos);
    CB_CHECK_EQ(call("M(int);", "M(2)").find("(argument "), std::string::npos);
});

// The object is made in the variable that stands for the parameter; no such argument may be left without its call.
CB_TEST("front_cplusplus_lowering.objects_for_inline_functions", [] {
    const char* const source =
        "struct M { M* me; int k; M(int); M(const M&); }; M now(); int out(int, M);\n"
        "inline int one(M m) { return m.me == &m; } inline int more(M m, int n) { while (n--) m.k++; return one(m); }\n"
        "int a(M& m) { return one(m) || one(now()) || one(M(3)); }\n"
        "int b(M& m, int n) { return n ? more(m, n) : out(one(m), now()); }\n";
    for (const int version : {800, 900, 1000})
        for (const char* const optimizing : {"/Od", "/O1", "/Ox", "/Oxb2"}) {
            if (version == 800 && std::string(optimizing) == "/O1") continue; // (1.52c has no such switch)
            CB_CHECK_EQ(through_the_generators(source, version, nullptr, optimizing), "a.cpp\n");
        }
});
