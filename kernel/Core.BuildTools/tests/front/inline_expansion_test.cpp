// Functions put in the place of their calls (build/front/inline_expansion.hpp): the trees that come of it, what is left a call, and what is left out.
//
// Which calls Microsoft's compilers expand was measured with Visual C++ 1.52c, 2.0 and 4.0. That the programs do the same is seen by the ones of
// 16 bits in subsystems/Build/tests/testdata/programs16 (functions_in_place.c, members_in_place.cpp), whose results are recorded.
#include <string>
#include <string_view>

#include "build/front/inline_expansion.hpp"
#include "build/front/parser.hpp"
#include "build/front/preprocessor.hpp"
#include "build/front/tree_text.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

struct Expanded {
    explicit Expanded(const std::string& text, std::string_view switches = "/Ox", Machine machine = Machine::Bits32) : unit(Target::of_switches(switches, machine)) {
        Preprocessor preprocessor(unit, [](const std::string&) { return std::nullopt; }, {});
        Parser(unit, preprocessor.run(text, "a.c"), nullptr).parse_unit();
        CB_CHECK_EQ(int(unit.diagnostics.errors()), 0);
        expand_inline(unit);
    }
    std::string body(std::string_view name) const {
        for (const ValueDeclaration* const d : unit.defined)
            if (const auto* const f = as<FunctionDeclaration>(d); f != nullptr && *f->name == name) return text_of(f->body);
        return "(there is none)";
    }
    bool calls(std::string_view from, const std::string& to) const { return body(from).find("(call " + to) != std::string::npos; }
    bool has(std::string_view name) const { return body(name) != "(there is none)"; }

    Unit unit;
};

int level(std::string_view switches, Machine machine = Machine::Bits32) { return Target::of_switches(switches, machine).inline_level; }

std::string times(int n, const std::string& text) {
    std::string all;
    for (int i = 0; i < n; ++i) all += text;
    return all;
}

const std::string kNames = "int g(int); void n0(void); extern int v;\n";

}  // namespace

CB_TEST("front_inline.what_the_switches_ask_for", [] {
    for (const char* s : {"/Ox", "/O1", "/O2", "/Ob1", "/Ob1 /Od", "/O2 /Ob1", "/Ogb1"}) CB_CHECK_EQ(level(s), 1);
    for (const char* s : {"/Ob2", "/Ox /Ob2", "/Ob2 /Ox", "/Oxb2", "/Oxb2 /Od"}) CB_CHECK_EQ(level(s), 2);
    for (const char* s : {"", "/Od", "/Og", "/Os", "/Ot", "/Ox /Od", "/Ox /Ob0", "/Ob0 /O2", "/Ox /NF", "/NF /Ob2"}) CB_CHECK_EQ(level(s), 0);
    // for 16 bits any switch that optimizes does
    for (const char* s : {"/Ox", "/Os", "/Og", "/Oe", "/Od /Ox"}) CB_CHECK_EQ(level(s, Machine::Bits16), 1);
    for (const char* s : {"", "/Od", "/Ox /Od", "/Osb0", "/Oxs /NF"}) CB_CHECK_EQ(level(s, Machine::Bits16), 0);
});

CB_TEST("front_inline.inline_functions_and_what_ob2_takes", [] {
    const std::string text = kNames + "__inline int i(int a) { return g(a) + 1; } static int s(int a) { return g(a) + 2; } int e(int a) { return g(a) + 3; } int t(int a) { return i(a) + s(a) + e(a); }";
    const Expanded one(text);
    CB_CHECK(!one.calls("t", "i") && one.calls("t", "s") && one.calls("t", "e") && one.calls("t", "g"));
    CB_CHECK(!one.has("i") && one.has("s") && one.has("e"));        // (nobody names it any more)
    const Expanded two(text, "/Oxb2");
    CB_CHECK(!two.calls("t", "i") && !two.calls("t", "s") && !two.calls("t", "e"));
    CB_CHECK(!two.has("i") && !two.has("s") && two.has("e"));
    const Expanded none(text, "/Od");
    CB_CHECK(none.calls("t", "i") && none.has("i"));
    // without optimization 2.0 leaves what is not inline alone, 1.52c does not
    CB_CHECK(Expanded(text, "/Ob2").calls("t", "s"));
    CB_CHECK(!Expanded(text, "/Ob2", Machine::Bits16).calls("t", "s"));
    // its address is taken; it is extern
    CB_CHECK(Expanded(kNames + "__inline int i(int a) { return g(a); } int (*p)(int) = i; int t(int a) { return i(a); }").has("i"));
    CB_CHECK(Expanded(kNames + "extern __inline int i(int a) { return g(a); } int t(int a) { return i(a); }").has("i"));
    // it is defined behind the call
    CB_CHECK(!Expanded(kNames + "__inline int i(int); int t(int a) { return i(a); } __inline int i(int a) { return g(a); }").calls("t", "i"));
});

CB_TEST("front_inline.parameters", [] {
    // what is read only is put where it is read; what is changed, or worked out by a call, has a variable
    CB_CHECK_EQ(Expanded(kNames + "__inline int i(int a) { return a + a; } int t(int k) { return i(k); }").body("t"), Expanded(kNames + "int t(int k) { return k + k; }").body("t"));
    const std::string twice = Expanded(kNames + "__inline int i(int a) { return a + a; } int t(int k) { return i(g(k)); }").body("t");
    CB_CHECK_EQ(twice.find("(call g"), twice.rfind("(call g"));
    CB_CHECK(twice.find("(call g") != std::string::npos);
    CB_CHECK(Expanded(kNames + "__inline int i(int a) { a++; return a; } int t(int k) { return i(k) + k; }").body("t").find("(post++ k)") == std::string::npos);
    // the last argument is worked out first, as a call has it
    const std::string both = Expanded("int g(int); int h(int); __inline int i(int a, int b) { return (a & b) + a + b; } int t(int k) { return i(g(k), h(k)); }").body("t");
    CB_CHECK(both.find("(call h") < both.find("(call g"));
    // ... and a pascal function's first one
    const std::string first = Expanded("int g(int); int h(int); __inline int _pascal i(int a, int b) { return (a & b) + a + b; } int t(int k) { return i(g(k), h(k)); }", "/Ox", Machine::Bits16).body("t");
    CB_CHECK(first.find("(call g") < first.find("(call h"));
});

CB_TEST("front_inline.bodies_that_are_no_expression", [] {
    const std::string loop = kNames + "__inline int i(int a) { int s = 0; while (a--) s += g(a); return s; }\n";
    // the body stands before the statement; what comes only sometimes stays behind its condition
    for (const char* use : {"return i(k);", "v = i(k) + 1;", "if (k && i(k)) v = 1;", "v = k ? i(k) : 2;", "while (i(k)) k--;", "do { if (k == 3) continue; k--; } while (i(k));", "for (; i(k); v += i(k)) { if (v) continue; k--; }",
                            "switch (i(k)) { case 1: v = i(2); }", "{ int x = k, y = i(x); v = y; }", "v = (k++, i(k));"}) {
        const Expanded e(loop + "int t(int k) { " + use + " return 0; }");
        CB_CHECK(!e.calls("t", "i") && e.calls("t", "g") && !e.has("i"));
    }
    // what is worked out before the call keeps its value
    const std::string before = Expanded(loop + "int t(int k) { return v + i(k); }").body("t");
    CB_CHECK(before.find(" v)") < before.find("(call g"));
    // nothing can stand before what __except asks
    CB_CHECK(Expanded(loop + "int t(int k) { __try { k = 1; } __except (i(k)) { k = 2; } return k; }").calls("t", "i"));
    CB_CHECK(!Expanded(kNames + "__inline int i(int a) { return g(a); } int t(int k) { __try { k = 1; } __except (i(k)) { k = 2; } return k; }").calls("t", "i"));
});

CB_TEST("front_inline.what_stays_a_call", [] {
    const auto stays = [](const std::string& i, std::string_view switches = "/Ox", Machine machine = Machine::Bits32) {
        const Expanded e(kNames + i + " int t(int a) { return i(a); }", switches, machine);
        return e.calls("t", "i") && e.has("i");
    };
    CB_CHECK(stays("__inline int i(int a, ...) { return g(a); }"));
    CB_CHECK(stays("__inline int i(int a) { __try { return g(a); } __except (1) { return 0; } }"));
    CB_CHECK(stays("__inline int i(int a) { __try { v = g(a); } __finally { n0(); } return v; }"));
    CB_CHECK(stays("__inline int i(a) int a; { return g(a); }"));
    CB_CHECK(!stays("__inline int i(a) int a; { return g(a); }", "/Ox", Machine::Bits16));
    CB_CHECK(stays("void* _alloca(unsigned); __inline int i(int a) { return g((int)_alloca(a)); }"));
    CB_CHECK(!stays("__inline int i(int a) { _asm nop\n return g(a); }"));
    CB_CHECK(stays("__inline int i(int a) { _asm nop\n return g(a); }", "/Ob1"));
    CB_CHECK(stays("__inline int i(int a) { _asm mov eax, a\n }"));
    CB_CHECK(stays("__inline int i(int a) { _asm nop\n return g(a); }", "/Ox", Machine::Bits16));
    // a function that calls itself is put in place once
    const Expanded r(kNames + "__inline int i(int a) { return a ? i(a - 1) + 1 : g(0); } int t(int a) { return i(a); }");
    CB_CHECK(r.calls("t", "i") && r.calls("t", "g") && r.has("i"));
    // two that call each other: the second is in the first by now
    const Expanded m(kNames + "__inline int j(int); __inline int i(int a) { return a ? j(a - 1) : g(0); } __inline int j(int a) { return a ? i(a - 1) : g(1); } int t(int a) { return i(a); }");
    CB_CHECK(m.has("i") && !m.has("j"));
});

CB_TEST("front_inline.pragmas", [] {
    CB_CHECK(Expanded(kNames + "#pragma auto_inline(off)\nstatic int i(int a) { return g(a); }\n#pragma auto_inline(on)\nstatic int j(int a) { return g(a); }\nint t(int a) { return i(a) + j(a); }", "/Oxb2").calls("t", "i"));
    CB_CHECK(!Expanded(kNames + "#pragma auto_inline(off)\n__inline int i(int a) { return g(a); }\nint t(int a) { return i(a); }").calls("t", "i"));
    const Expanded none(kNames + "__inline int i(int a) { return g(a); }\n#pragma inline_depth(0)\nint t(int a) { return i(a); }\n#pragma inline_depth()\nint u(int a) { return i(a); }");
    CB_CHECK(none.calls("t", "i") && !none.calls("u", "i"));
    // 2.0 asks the function a call is written in, 1.52c the one that grows
    const std::string three = kNames + "__inline int a1(int a) { return g(a); }\n__inline int a2(int a) { return a1(a); }\n__inline int a3(int a) { return a2(a); }\n#pragma inline_depth(1)\nint t(int a) { return a3(a); }";
    CB_CHECK(Expanded(three).calls("t", "g"));
    CB_CHECK(Expanded(three, "/Ox", Machine::Bits16).calls("t", "a2"));
    // eight deep, and no more
    std::string deep = kNames + "__inline int a0(int a) { return g(a); }\n";
    for (int i = 1; i < 10; ++i) deep += "__inline int a" + std::to_string(i) + "(int a) { return a" + std::to_string(i - 1) + "(a); }\n";
    CB_CHECK(Expanded(deep + "int t(int a) { return a7(a); }").calls("t", "g"));
    CB_CHECK(Expanded(deep + "int t(int a) { return a9(a); }").calls("t", "a1"));
    const std::string itself = Expanded(kNames + "#pragma inline_recursion(on)\n#pragma inline_depth(3)\n__inline int i(int a) { return a ? i(a - 1) + 1 : g(0); } int t(int a) { return i(a); }").body("t");
    std::size_t calls = 0;
    for (std::size_t at = itself.find("(call g"); at != std::string::npos; at = itself.find("(call g", at + 1)) ++calls;
    CB_CHECK_EQ(int(calls), 3);
});

// So many statements a function may have before it stays a call.
CB_TEST("front_inline.how_much_is_too_much", [] {
    const auto in_place = [](const std::string& kind, const std::string& statement, int n, int calls, std::string_view switches, Machine machine = Machine::Bits32) {
        return !Expanded(kNames + kind + " void i(int a) { " + times(n, statement) + " } void t(int a) { " + times(calls, "i(a); ") + "}", switches, machine).calls("t", "i");
    };
    struct Case {
        const char* statement;
        int most;
    };
    for (const Case& c : {Case{"n0();", 247}, Case{"g(a);", 141}, Case{"g(a + 1);", 109}, Case{"v = a;", 197}, Case{"v = v * a + 3;", 98}, Case{"if (a) n0();", 123}, Case{"if (a) v = 1; else v = 2;", 70}, Case{"while (v) n0();", 98}}) {
        CB_CHECK(in_place("__inline", c.statement, c.most, 1, "/Ox"));
        CB_CHECK(!in_place("__inline", c.statement, c.most + 1, 1, "/Ox"));
    }
    for (const Case& c : {Case{"n0();", 97}, Case{"g(a);", 55}, Case{"g(a + 1);", 43}, Case{"v = a;", 77}}) {
        CB_CHECK(in_place("__inline", c.statement, c.most, 1, "/Ox", Machine::Bits16));
        CB_CHECK(!in_place("__inline", c.statement, c.most + 1, 1, "/Ox", Machine::Bits16));
    }
    // /Ob2 by itself: small ones, but a static one that is called once is not measured so
    CB_CHECK(in_place("static", "n0();", 40, 2, "/Oxb2") && !in_place("static", "n0();", 41, 2, "/Oxb2") && in_place("static", "n0();", 247, 1, "/Oxb2") && !in_place("", "n0();", 41, 1, "/Oxb2"));
});
