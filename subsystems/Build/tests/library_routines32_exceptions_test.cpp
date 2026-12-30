// Exceptions of C++ with our own routines alone: programs compiled by WinCompiler, linked with nothing of Microsoft's but Windows itself, which runs them.
#include <set>
#include <string>
#include <vector>

#include "build/library_routines32.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"
#include "library_routines32_run.hpp"

namespace {

using namespace cb;
using library_routines32_test::Ran;
using library_routines32_test::run;

}  // namespace

CB_TEST("library_routines32.a_thrown_object_is_caught_by_its_type_and_its_bases", [] {
    if (!sys::kWindows) return;
    const Ran ran = run(R"(
void t_int() { throw 5; } void t_c() { throw C(); } void t_pc() { static C c; throw &c; } void t_const() { static C c; const C* p = &c; throw p; }
void t_v() { throw V(); } void t_t() { T a(1); throw T(2); } void t_text() { throw "text"; } void t_double() { throw 2.5; } void t_soft() { RaiseException(0xE0001234, 0, 0, 0); }
void t_fault() { *(volatile int*)0 = 1; }
void one(F f) {
    T outer(3);
    try { T in(4); f(); }
    catch (int i) { say("int", i); }
    catch (B& b) { say("B&", b.g()); }
    catch (A a) { say("A", a.f()); }
    catch (B* b) { say("B*", b->g()); }
    catch (const A* a) { say("A*", a->a); }
    catch (T t) { T u(5); say("T", t.n); }
    catch (const char* s) { say(s); say(" "); }
    catch (...) { T u(6); say("any "); }
}
void program() { F all[] = { t_int, t_c, t_pc, t_const, t_v, t_t, t_text, t_double, t_soft, t_fault }; for (int i = 0; i < 10; i++) { one(all[i]); say("\n"); } }
)");
    CB_CHECK_EQ(ran.out,
                "+3 +4 -4 int5 -3 \n+3 +4 -4 B&33 -3 \n+3 +4 -4 B*33 -3 \n+3 +4 -4 A*1 -3 \n+3 +4 -4 A11 -3 \n+3 +4 +1 +2 c102 -1 -4 +5 T102 -5 -102 -2 -3 \n"
                "+3 +4 -4 text -3 \n+3 +4 -4 +6 any -6 -3 \n+3 +4 -4 +6 any -6 -3 \n+3 +4 -4 +6 any -6 -3 \n");
    CB_CHECK_EQ(ran.exit, 0);
});

// The object lives while any handler has it, however often it is thrown again, and is destroyed once.
CB_TEST("library_routines32.an_exception_thrown_again_is_the_same_object", [] {
    if (!sys::kWindows) return;
    const Ran ran = run(R"(
void t() { T a(1); throw T(2); }
void inner() { try { throw; } catch (T& t) { say("inner", t.n); } }
void program() {
    try { t(); } catch (T& t) { inner(); say("outer", t.n); inner(); }
    say("\n");
    try { T a(7); try { T b(8); t(); } catch (T& t) { T x(20); t.n = 50; throw; } } catch (T t) { say("again", t.n); }
    say("\n");
    try { try { RaiseException(0xE0001234, 0, 0, 0); } catch (...) { T x(9); throw; } } catch (int) { say("int "); } catch (...) { say("any "); }
}
)");
    CB_CHECK_EQ(ran.out, "+1 +2 -1 inner2 outer2 inner2 -2 \n+7 +8 +1 +2 -1 -8 +20 c150 -20 -7 again150 -150 -50 \n+9 -9 any ");
    CB_CHECK_EQ(ran.exit, 0);
});

// Tries in a handler of the same function, one that leaves it, and a destructor with a try of its own.
CB_TEST("library_routines32.handlers_go_on_after_a_try_of_their_own", [] {
    if (!sys::kWindows) return;
    const Ran ran = run(R"(
struct U { ~U() { try { throw 3; } catch (int i) { say("~U", i); } } };
struct M { T a, b; M() : a(100), b(101) { throw 8; } };
void many() {
    for (int i = 0; i < 4; i++) {
        T l(30 + i);
        try { if (i == 3) break; T k(40 + i); if (i & 1) throw T(60 + i); throw i; }
        catch (int n) {
            T m(70);
            try { T q(71); throw T(80 + n); } catch (T& t) { say("in", t.n); try { throw 1.5; } catch (double) { say("deep "); } }
            say("back", n);
            if (n == 2) goto out;
        }
        catch (T& t) { try { throw 'x'; } catch (char) { } say("still", t.n); continue; }
        say("\n");
    }
out:
    say("out\n");
}
void program() {
    many();
    try { U u; T t(90); throw T(91); } catch (T& t) { say("five", t.n); }
    try { M m; } catch (int i) { say("six", i); }
    say("\n");
    try { try { throw T(1); } catch (T& t) { T x(2); throw 6; } } catch (int i) { say("int", i); }
}
)");
    CB_CHECK_EQ(ran.out,
                "+30 +40 -40 +70 +71 +80 -71 in80 deep -80 back0 -70 \n-30 +31 +41 +61 -41 still61 -61 -31 +32 +42 -42 +70 +71 +82 -71 in82 deep -82 back2 -70 -32 out\n"
                "+90 +91 -90 ~U3 five91 -91 +100 +101 -101 -100 six8 \n+1 +2 -2 -1 int6 ");
    CB_CHECK_EQ(ran.exit, 0);
});

CB_TEST("library_routines32.an_exception_that_nothing_catches_ends_the_program", [] {
    if (!sys::kWindows) return;
    CB_CHECK_EQ(run("void program() { T t(1); throw 1; }").exit, 3);
    const std::string head = "typedef void (*TH)(); TH set_terminate(TH); void stop() { say(\"stop\"); ExitProcess(5); }\n";
    const Ran again = run(head + "void program() { set_terminate(stop); try { throw; } catch (...) { say(\"any\"); } }");
    CB_CHECK_EQ(again.out, "stop");
    CB_CHECK_EQ(again.exit, 5);
    const Ran leaves = run(head + "struct D { ~D() { throw 2; } }; void program() { set_terminate(stop); try { D d; throw 1L; } catch (long) { say(\"long\"); } catch (int) { say(\"int\"); } }");
    CB_CHECK_EQ(leaves.out, "stop");
    CB_CHECK_EQ(leaves.exit, 5);
    const Ran copied = run(head + "struct D { D() {} D(const D&) { throw 2; } }; void program() { set_terminate(stop); static D d; try { throw D(); } catch (D d) { say(\"D\"); } catch (int) { say(\"int\"); } }");
    CB_CHECK_EQ(copied.out, "stop");
});

// The system's exceptions as those of C++, by a function that each thread sets for itself; and what a program does about one that it did not expect.
CB_TEST("library_routines32.the_systems_exceptions_are_translated", [] {
    if (!sys::kWindows) return;
    const Ran ran = run(R"(
struct _EXCEPTION_POINTERS { unsigned long* record; void* context; };
typedef void (*Translator)(unsigned, _EXCEPTION_POINTERS*); Translator _set_se_translator(Translator);
struct Fault { unsigned code; Fault(unsigned c) : code(c) {} };
void passes(unsigned code, _EXCEPTION_POINTERS* p) { say(p->record[0] == code ? "seen " : "? "); }
void translates(unsigned code, _EXCEPTION_POINTERS*) { throw Fault(code & 0xFFFF); }
void inner() { T t(1); try { T u(2); RaiseException(0xE0001234, 0, 0, 0); } catch (int) { say("int "); } }
void outer() { try { inner(); } catch (Fault& f) { say("fault", f.code); } catch (...) { say("any "); } }
unsigned long __stdcall thread(void*) { outer(); return 0; }
void program() {
    unsigned long id;
    outer(); say("\n");
    _set_se_translator(passes); outer(); say("\n");
    say(_set_se_translator(translates) == passes ? "" : "? "); outer(); say("\n");
    WaitForSingleObject(CreateThread(0, 0, thread, 0, 0, &id), ~0ul); say("\n");
    try { throw 5; } catch (int i) { say("int", i); }
}
)");
    CB_CHECK_EQ(ran.out, "+1 +2 -2 -1 any \n+1 +2 seen seen -2 -1 any \n+1 +2 -2 -1 fault4660 \n+1 +2 -2 -1 any \nint5 ");
    const Ran wrong = run("void unexpected(); typedef void (*H)(); H set_unexpected(H); void h() { say(\"h\"); } void program() { set_unexpected(h); unexpected(); }");
    CB_CHECK_EQ(wrong.out, "h");
    CB_CHECK_EQ(wrong.exit, 3);
});

// setjmp in a function of C++: a longjmp to it destroys what was made since, in the functions between and in its own.
CB_TEST("library_routines32.a_longjmp_destroys_what_it_leaves", [] {
    if (!sys::kWindows) return;
    const Ran ran = run(R"(
extern "C" { int __cdecl _setjmp(int*); void __cdecl longjmp(int*, int); }
int place[16];
void far_away(int k) { T t(9); longjmp(place, k); }
void plain() { int r = _setjmp(place); if (r) { say("plain", r); return; } far_away(0); }
void objects() { T a(1); int r = _setjmp(place); if (r) { say("back", r); return; } T b(2); { T c(4); far_away(5); } }
void tries() { T a(1); try { int r = _setjmp(place); if (r == 0) { T b(2); far_away(6); } say("in", r); throw r; } catch (int i) { say("caught", i); } }
void handlers() { try { throw T(3); } catch (T& t) { int r = _setjmp(place); if (r == 0) { T b(2); try { throw 1; } catch (int) { T c(5); far_away(7); } } say("in", r); say("still", t.n); } }
void leaves() { T a(1); int r = _setjmp(place); if (r) { say("left", r); return; } try { throw T(3); } catch (T& t) { T b(2); far_away(8); } }
void blocks() { int r = _setjmp(place); if (r) { say("blocks", r); return; } __try { __try { far_away(7); } __finally { say("finally "); } } __except (1) { say("wrong "); } }
void plain_again() { int r = _setjmp(place); if (r) { say("again", r); return; } far_away(4); }
void program() { plain(); say("\n"); objects(); say("\n"); tries(); say("\n"); handlers(); say("\n"); leaves(); say("\n"); blocks(); plain_again(); }
)");
    CB_CHECK_EQ(ran.out,
                "+9 -9 plain1 \n+1 +2 +4 +9 -9 -4 -2 back5 -1 \n+1 +2 +9 -9 -2 in6 caught6 -1 \n+3 +2 +5 +9 -9 -5 -2 in7 still3 -3 \n+1 +3 +2 +9 -9 -2 -3 left8 -1 \n+9 -9 finally blocks7 +9 -9 again4 ");
    CB_CHECK_EQ(ran.exit, 0);
});

CB_TEST("library_routines32.of_an_array_what_was_made_is_destroyed", [] {
    if (!sys::kWindows) return;
    const Ran ran = run(R"(
int made, stops;
struct E { int n; E() : n(++made) { if (n == stops) throw n; say("+", n); } ~E() { say("-", n); if (n == 10) throw n; } };
void array(int stop) { made = 0; stops = stop; try { E all[4]; say("all "); } catch (int i) { say("caught", i); } say("\n"); }
void program() { array(0); array(3); array(1); try { made = 7; stops = 0; E all[4]; } catch (int i) { say("caught", i); } }
)");
    CB_CHECK_EQ(ran.out, "+1 +2 +3 +4 all -4 -3 -2 -1 \n+1 +2 -2 -1 caught3 \ncaught1 \n+8 +9 +10 +11 -11 -10 -9 -8 caught10 ");
    CB_CHECK_EQ(ran.exit, 0);
});

CB_TEST("library_routines32.each_thread_has_its_own_exceptions", [] {
    if (!sys::kWindows) return;
    const Ran ran = run(R"(
unsigned long __stdcall thread(void* p) {
    int bad = 0;
    for (int i = 0; i < 2000; i++) {
        int me = (int)p * 10000 + i;
        try { try { throw me; } catch (int& v) { if (v != me) ++bad; if (i % 100 == 0) Sleep(0); throw; } } catch (int v) { if (v != me) ++bad; }
    }
    return bad;
}
void program() {
    void* h[4]; unsigned long id, r, sum = 0; int i;
    for (i = 0; i < 4; i++) h[i] = CreateThread(0, 0, thread, (void*)(i + 1), 0, &id);
    for (i = 0; i < 4; i++) { WaitForSingleObject(h[i], ~0ul); GetExitCodeThread(h[i], &r); sum += r; }
    say("wrong", sum);
}
)");
    CB_CHECK_EQ(ran.out, "wrong0 ");
});

// For a linker that takes Microsoft's objects: the same routines, and what they need of the system.
CB_TEST("library_routines32.one_text_makes_both_forms_of_an_object", [] {
    const std::set<std::string> names = {"___CxxFrameHandler", "codebreaker_catches", "codebreaker_catch", "codebreaker_unwind_to", "?terminate@@YAXXZ", "codebreaker_on_terminate", "__except_list"};
    CB_CHECK_EQ(int(build::library_routines32_object(names, build::ObjectForm::Omf).at(0)), 0x80);
    const Bytes coff = build::library_routines32_object(names, build::ObjectForm::Coff);
    CB_CHECK(coff.at(0) == 0x4C && coff.at(1) == 0x01);
    std::string system;
    for (const auto& [name, symbol] : build::library_routines32_imports(names)) system += name + " " + symbol + ";";
    CB_CHECK_EQ(system, "RtlUnwind _RtlUnwind@16;ExitProcess _ExitProcess@4;");
    std::vector<std::string> lines = {"import '_ExitProcess@4' 'KERNEL32'.'ExitProcess'"};
    build::library_routines32_import_lines(names, lines, [](const std::string& name) { return name == "RtlUnwind"; });
    CB_CHECK_EQ(lines.size(), std::size_t(1));
    build::library_routines32_import_lines(names, lines);
    CB_CHECK_EQ(lines.back(), "import '_RtlUnwind@16' 'KERNEL32'.'RtlUnwind'");
});

// A module that has the routines from another keeps that.
CB_TEST("library_routines32.what_the_module_imports_is_not_missing", [] {
    const Bytes object = build::library_routines32_object({"codebreaker_catch"});   // (it calls other routines)
    CB_CHECK(build::library_routines32_missing({&object, 1}).contains("codebreaker_part"));
    const std::vector<std::string> lines = {"import 'codebreaker_part' 'MSVCRT'.'part'"};
    CB_CHECK(!build::library_routines32_missing({&object, 1}, lines).contains("codebreaker_part"));
});

// What a link lacks is read out of the linker's messages; the library has a member for each routine, and an index that leads to it.
CB_TEST("library_routines32.a_library_of_what_a_link_lacks", [] {
    const std::set<std::string> names = build::library_routines32_named(
        "a.obj : error LNK2001: unresolved external symbol \"__alldiv\"\r\na.obj : error LNK2001: unresolved external symbol \"void __cdecl terminate(void)\" (?terminate@@YAXXZ)\r\n"
        "a.obj : error LNK2001: unresolved external symbol \"_mine\"\r\na.exe : error LNK1120: 3 unresolved externals\r\n");
    CB_CHECK(names.contains("__alldiv") && names.contains("codebreaker_divide") && names.contains("?terminate@@YAXXZ") && names.contains("codebreaker_on_terminate"));
    CB_CHECK_EQ(names.size(), std::size_t{4});
    CB_CHECK(build::library_routines32_named("a.obj : error LNK2001: unresolved external symbol \"_mine\"\r\n").empty());

    const Bytes library = build::library_routines32_archive(names);
    const std::string text(library.begin(), library.end());
    constexpr std::size_t kMagic = 8, kHead = 60;
    CB_CHECK(text.starts_with("!<arch>\n/ "));
    const auto number = [&](std::size_t at) { return std::size_t{library.at(at)} << 24 | std::size_t{library.at(at + 1)} << 16 | std::size_t{library.at(at + 2)} << 8 | library.at(at + 3); };
    CB_CHECK_EQ(number(kMagic + kHead), names.size());
    for (std::size_t i = 0; i < names.size(); ++i) {
        const std::size_t at = number(kMagic + kHead + 4 + 4 * i);
        CB_CHECK_EQ(text.substr(at, 8), "routine" + std::to_string(i));
        CB_CHECK_EQ(int{library.at(at + kHead)} | library.at(at + kHead + 1) << 8, 0x14C);      // (an object for the i386)
    }
});
