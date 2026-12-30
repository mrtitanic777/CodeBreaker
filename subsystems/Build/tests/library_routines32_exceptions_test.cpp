// Exceptions of C++ with our own routines alone: programs compiled by WinCompiler, linked with nothing of Microsoft's but Windows itself, which runs them.
#include <algorithm>
#include <chrono>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "build/library_routines32.hpp"
#include "build/own_compiler.hpp"
#include "build/x86link/x86link.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"

namespace {

using namespace cb;

// Each program writes what it does: +n and -n an object made and destroyed, cn one copied.
constexpr std::string_view kHead = R"(extern "C" {
void __stdcall ExitProcess(unsigned); void* __stdcall GetStdHandle(unsigned long); int __stdcall WriteFile(void*, const void*, unsigned long, unsigned long*, void*);
void __stdcall RaiseException(unsigned long, unsigned long, unsigned long, const unsigned long*);
void* __stdcall CreateThread(void*, unsigned long, unsigned long (__stdcall*)(void*), void*, unsigned long, unsigned long*);
unsigned long __stdcall WaitForSingleObject(void*, unsigned long); int __stdcall GetExitCodeThread(void*, unsigned long*); void __stdcall Sleep(unsigned long);
}
void say(const char* s) { unsigned long n = 0, done; while (s[n]) ++n; WriteFile(GetStdHandle(~0ul - 10), s, n, &done, 0); }
void say(const char* s, int n) { say(s); char t[12]; int i = 11; t[11] = 0; do t[--i] = (char)('0' + n % 10); while (n /= 10); say(t + i); say(" "); }
struct T { int n; T(int i) : n(i) { say("+", n); } T(const T& t) : n(t.n + 100) { say("c", n); } ~T() { say("-", n); } };
struct A { int a; A() : a(1) {} virtual int f() { return 10 + a; } };
struct B { int b; B() : b(2) {} virtual int g() { return 20 + b; } };
struct C : A, B { int c; C() : c(3) {} int g() { return 30 + c; } };
struct V : virtual A { int v; V() : v(4) {} int f() { return 40 + v; } };
typedef void (*F)();
void program();
extern "C" void start() { program(); ExitProcess(0); }
)";

struct Ran {
    std::string out;
    int exit = 0;
};

// `body` has the function `program`.
Ran run(std::string_view body) {
    const fs::ScopedTempDir dir("cb-exceptions32");
    fs::write_text(dir.path() / "t.cpp", std::string(kHead) + std::string(body));
    const auto compiled = build::tools::compile_c(build::tools::Bits::ThirtyTwo, {"/nologo", "/c", "/GX", "/NF", "t.cpp"}, dir.path());
    CB_CHECK_EQ(compiled.exit_code, 0);
    if (compiled.exit_code != 0) return {compiled.out, -1};
    const Bytes object = fs::read_file(dir.path() / "t.obj");
    std::set<std::string> wanted = build::library_routines32_missing({&object, 1});
    fs::write_file(dir.path() / "library.obj", build::library_routines32_object(wanted));
    std::vector<std::string> line = {"option", "quiet", "format", "windows", "nt", "runtime", "console", "option", "start='_start'", "option", "nodefaultlibs", "name", "t.exe", "file", "t.obj,library.obj"};
    std::vector<build::SystemRoutine> system = build::library_routines32_imports(wanted);
    for (const auto& [name, symbol] : std::vector<build::SystemRoutine>{{"GetStdHandle", "_GetStdHandle@4"}, {"WriteFile", "_WriteFile@20"}, {"CreateThread", "_CreateThread@24"}, {"WaitForSingleObject", "_WaitForSingleObject@8"},
                                                                    {"GetExitCodeThread", "_GetExitCodeThread@8"}, {"Sleep", "_Sleep@4"}, {"ExitProcess", "_ExitProcess@4"}, {"RaiseException", "_RaiseException@16"}})
        if (std::ranges::find(system, symbol, &build::SystemRoutine::symbol) == system.end()) system.push_back({name, symbol});
    for (const auto& [name, symbol] : system) line.insert(line.end(), {"import", "'" + symbol + "'", "KERNEL32." + name});
    const auto linked = build::x86link::link(line, dir.path());
    CB_CHECK_EQ(linked.out + linked.err, "");
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(dir.path() / "t.exe")};
    spec.timeout = std::chrono::seconds(60);
    const auto done = process::run(spec);
    return {std::string(done.out.begin(), done.out.end()), static_cast<int>(done.exit_code)};
}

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
