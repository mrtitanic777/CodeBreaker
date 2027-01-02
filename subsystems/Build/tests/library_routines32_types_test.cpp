// dynamic_cast, typeid and the library's classes for them with our own routines alone (library_routines32_types.cpp).
#include <string>

#include "core/sys.hpp"
#include "core/testing.hpp"
#include "library_routines32_run.hpp"

namespace {

using namespace cb;
using library_routines32_test::Ran;
using library_routines32_test::run;

const std::string kClasses = R"(
class type_info { public: virtual ~type_info(); int operator==(const type_info&) const; int operator!=(const type_info&) const; int before(const type_info&) const; const char* raw_name() const; const char* name() const;
private: void* d; char n[1]; type_info(const type_info&); };
class exception { public: exception(); exception(const char* const&); exception(const exception&); exception& operator=(const exception&); virtual ~exception(); virtual const char* what() const;
private: const char* w; int f; };
class bad_cast : public exception { public: bad_cast(const char* const&); bad_cast(const bad_cast&); virtual ~bad_cast(); };
class bad_typeid : public exception { public: bad_typeid(const char*); bad_typeid(const bad_typeid&); virtual ~bad_typeid(); };
struct P { int p; P() : p(1) {} virtual ~P() {} };
struct Q { int q; Q() : q(2) {} virtual int f() { return 2; } };
struct R : P, Q { int r; };
struct S : virtual P { int s; };
struct U : virtual P { int u; };
struct W : S, U, Q { int w; };
struct X : P { int x; };
struct Y : P { int y; };
struct Z : X, Y, Q { int z; };
struct N : private P, public Q { int n; };
)";

}  // namespace

CB_TEST("library_routines32.a_dynamic_cast_finds_the_part_or_nothing", [] {
    if (!sys::kWindows) return;
    const Ran ran = run(kClasses + R"(
void at(void* whole, void* part) { if (part == 0) say("- "); else say("", (char*)part - (char*)whole); }
#define ALL(whole, p) at(whole, dynamic_cast<P*>(p)); at(whole, dynamic_cast<Q*>(p)); at(whole, dynamic_cast<R*>(p)); at(whole, dynamic_cast<S*>(p)); at(whole, dynamic_cast<U*>(p)); \
    at(whole, dynamic_cast<W*>(p)); at(whole, dynamic_cast<X*>(p)); at(whole, dynamic_cast<Y*>(p)); at(whole, dynamic_cast<Z*>(p)); at(whole, dynamic_cast<void*>(p)); say(typeid(*p).raw_name()); say("\n");
void program() {
    R r; W w; Z z; N n; P* p; Q* q;
    p = &r; ALL(&r, p) q = &r; ALL(&r, q) p = &w; ALL(&w, p) q = &w; ALL(&w, q) p = (X*)&z; ALL(&z, p) p = (Y*)&z; ALL(&z, p) q = &z; ALL(&z, q) q = &n; ALL(&n, q)
    p = 0; at(&r, dynamic_cast<R*>(p)); at(&r, dynamic_cast<void*>(p));
}
)",
                        {"/vc40", "/GR"});
    CB_CHECK_EQ(ran.out,
                "0 8 0 - - - - - - 0 .?AUR@@\n0 8 0 - - - - - - 0 .?AUR@@\n28 0 - 8 16 0 - - - 0 .?AUW@@\n28 0 - 8 16 0 - - - 0 .?AUW@@\n"
                "0 24 - - - - 0 12 0 0 .?AUZ@@\n12 24 - - - - 0 12 0 0 .?AUZ@@\n- 24 - - - - 0 12 0 0 .?AUZ@@\n- 8 - - - - - - - 0 .?AUN@@\n- - ");
    CB_CHECK_EQ(ran.exit, 0);
});

CB_TEST("library_routines32.the_librarys_exceptions_are_thrown_and_caught", [] {
    if (!sys::kWindows) return;
    const Ran ran = run(kClasses + R"(
struct Mine : exception { Mine() : exception("mine") {} };
void program() {
    R r; P& p = r; P* none = 0; int junk[2] = { 0, 0 }; P* no = (P*)junk;
    try { dynamic_cast<X&>(p); } catch (bad_cast& e) { say(e.what()); say(";"); }
    try { dynamic_cast<X&>(p); } catch (exception e) { say(e.what()); say(";"); }
    try { dynamic_cast<X&>(p); } catch (bad_cast e) { bad_cast f(e); exception g; say(g.what()); g = f; say(";"); say(g.what()); say(typeid(e) == typeid(bad_cast) && typeid(f) != typeid(g) ? ";" : "?"); }
    try { typeid(*none); } catch (bad_cast&) { say("no"); } catch (bad_typeid& e) { say(e.what()); say(";"); }
    try { typeid(*no); } catch (bad_typeid& e) { say(e.what()); say(";"); }
    try { dynamic_cast<R*>((P*)16); } catch (bad_typeid& e) { say(e.what()); say(";"); }
    try { throw Mine(); } catch (exception& e) { say(e.what()); say(typeid(e).raw_name()); }
    exception* made = new Mine; say(made->what()); delete made;
    say(" ", typeid(P).before(typeid(Q)) * 10 + typeid(Q).before(typeid(P))); say(typeid(typeid(int)).raw_name());
}
)",
                        {"/vc40", "/GR"});
    CB_CHECK_EQ(ran.out,
                "bad dynamic_cast;bad dynamic_cast;unknown exception;bad dynamic_cast;typeid of a null pointer;no type at run time;no type at run time;mine.?AUMine@@mine 10 .?AVtype_info@@");
    CB_CHECK_EQ(ran.exit, 0);
});

CB_TEST("library_routines32.a_function_that_is_not_there_ends_the_program", [] {
    if (!sys::kWindows) return;
    CB_CHECK_EQ(run("struct K { K() { g(); } void g() { f(); } virtual void f() = 0; }; struct L : K { void f() {} }; void program() { L l; }").exit, 255);
});

// The texts are those that Visual C++ 4.0's library gives for the same types.
CB_TEST("library_routines32.type_info_has_the_name_in_cpp_words", [] {
    if (!sys::kWindows) return;
    const Ran ran = run(kClasses + R"(
namespace n { struct T {}; namespace m { class D { public: class X {}; }; } }
struct Me { int a; int go(int) const; }; enum E { e1 }; union L { int a; };
template <class T> struct V { T t; }; template <class T, int I> class W2 { T t; }; template <class T, class K> struct H {};
typedef void (*F1)(); typedef int (__stdcall* F2)(int, const char*, const char*, ...); typedef F1 (*F3)(F1, F1); typedef int (Me::*M1)(int) const; typedef int Me::*M2; typedef int (*A1)[3];
typedef int (*(*A2)())[3]; typedef Me (*S1)(Me, const Me&); typedef const Me (*S2)(); typedef int (*A3[4])(int); typedef H<V<int>, V<int> > H2; typedef char* const A4[2][3]; typedef int F4(int, ...); typedef W2<Me, -7> W7; typedef W2<int, 100000> Wb;
#define SAY(t) say(typeid(t).name()); say("|");
void program() {
    SAY(int) SAY(unsigned char) SAY(__int64) SAY(void) SAY(P) SAY(n::m::D::X) SAY(E) SAY(L) say("\n");
    SAY(const int*) SAY(const char* const*) SAY(void**) SAY(n::T*) SAY(A1) SAY(M1) SAY(M2) say("\n");
    SAY(F1) SAY(F2) SAY(F3) SAY(A2) SAY(S1) SAY(S2) SAY(A3) say("\n");
    SAY(V<n::T>) SAY(H2) SAY(W7) SAY(Wb) SAY(V<const char*>*) say("\n");
    struct Local { int a; }; SAY(Local) SAY(V<Local>*) SAY(A4) SAY(F4) say("\n");
    P* p = new R; const char* name = typeid(*p).name(); say(name); if (name == typeid(R).name()) say(" kept"); delete p;
}
)", {"/vc40", "/GR"});
    CB_CHECK_EQ(ran.out,
                "int|unsigned char|__int64|void|struct P|class n::m::D::X|enum E|union L|\n"
                "int const *|char const * const *|void * *|struct n::T *|int (*)[3]|int (__thiscall Me::*)(int)const|int Me::*|\n"
                "void (__cdecl*)(void)|int (__stdcall*)(int,char const *,char const *,...)|void (__cdecl*(__cdecl*)(void (__cdecl*)(void),void (__cdecl*)(void)))(void)|"
                "int (* (__cdecl*)(void))[3]|struct Me  (__cdecl*)(struct Me,struct Me const &)|struct Me const  (__cdecl*)(void)|int (__cdecl*[4])(int)|\n"
                "struct V<struct n::T>|struct H<struct V<int>,struct V<int>>|class W2<struct Me,-7>|class W2<int,100000>|struct V<char const *> *|\n"
                "struct Local|struct V<struct Local> *|char * [2][3]|int __cdecl(int,...)|\n"
                "struct R kept");
    CB_CHECK_EQ(ran.exit, 0);
});

// NOTEPAD's sub_00440C with 80h on both sides: a one-byte global that the decompiler names char is defined as one (decompile.c_text.a_global_named_char_has_a_sign).
CB_TEST("build.library_routines32.two_bytes_of_80h_are_equal", [] {
    if (!sys::kWindows) return;
    const auto differs = [](const char* type) {
        return run(std::string("unsigned char place[1];\n#define cRam00405080 (*(") + type + " *)place)\nint differs(int self) { return (char)self != cRam00405080; }\n" +
                   "void program() { place[0] = 0x80; say(\"\", differs(0x80)); say(\"\", differs(0x81)); place[0] = 0x7F; say(\"\", differs(0x7F)); }\n")
            .out;
    };
    CB_CHECK_EQ(differs("char"), "0 1 0 ");
    CB_CHECK_EQ(differs("unsigned char"), "1 1 0 ");   // (as it was defined: never equal)
});
