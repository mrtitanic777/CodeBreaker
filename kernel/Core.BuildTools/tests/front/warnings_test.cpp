// What is said of code that is right but looks wrong (build/front/warnings.hpp, uninitialized.hpp). Every line below
// was given to Visual C++ 1.52c, 2.0 and 4.0 at /W4: the numbers, the lines and the words are theirs.
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "build/front/cplusplus/cplusplus.hpp"
#include "build/front/parser.hpp"
#include "build/front/preprocessor.hpp"
#include "build/front/uninitialized.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

struct Compiler {
    int version;
    Language language = Language::C;
    int level = 4;
};
constexpr Compiler kC16{800}, kC20{900}, kC40{1000};
constexpr Compiler kCpp16{800, Language::Cpp}, kCpp20{900, Language::Cpp}, kCpp40{1000, Language::Cpp};

// "4100(2) 4244(3)": the numbers with their lines; with their words in `words`.
struct Said {
    std::string numbers, words;
};
Said said(Compiler with, const std::string& text) {
    Target target = Target::of_switches("/Ox", with.version < 900 ? Machine::Bits16 : Machine::Bits32);
    target.version = with.version;
    target.language = with.language;
    Unit unit(target);
    unit.diagnostics.set_warning_level(with.level);
    Preprocessor preprocessor(unit, [](const std::string&) { return std::nullopt; }, {});
    TokenList tokens = preprocessor.run(text, "a.cpp");
    const std::unique_ptr<CppParts> cpp =
        with.language == Language::Cpp ? cplusplus::make_cpp_parts(unit, "a.cpp", true) : nullptr;
    Parser(unit, std::move(tokens), cpp.get()).parse_unit();
    warn_of_uninitialized(unit);
    CB_CHECK_EQ(int(unit.diagnostics.errors()), 0);
    Said out;
    for (const Diagnostic& d : unit.diagnostics.all()) {
        out.numbers +=
            (out.numbers.empty() ? "" : " ") + std::to_string(d.number) + "(" + std::to_string(d.at.line) + ")";
        out.words += d.text + "\n";
    }
    return out;
}
std::string numbers(Compiler with, const std::string& text) {
    return said(with, text).numbers;
}
bool says(Compiler with, const std::string& text, std::string_view words) {
    return said(with, text).words.find(words) != std::string::npos;
}

const std::string kNames =
    "extern int i, g(int); extern unsigned u; extern long l; extern char c; extern short s; extern unsigned short w; "
    "extern float f; extern double d; void h(char);\n";
std::string in_function(const std::string& statements) {
    return kNames + "void t(void) {\n" + statements + "\n}\n";
}

} // namespace

CB_TEST("front_warnings.numbers_that_may_be_cut_off", [] {
    for (const char* one : {"c = i;", "s = i;", "w = u;", "c = l;", "i = d;", "f = d;", "c += i;"})
        CB_CHECK_EQ(numbers(kC20, in_function(one)), std::string("4244(3)"));
    for (const char* one : {"c = 1;", "c = (char)i;", "u = i;", "i = u;", "i = l;", "f = s;", "d = f;", "w |= i;",
                            "w &= i;", "w <<= i;", "i = c;", "c = 'a';"})
        CB_CHECK_EQ(numbers(kC20, in_function(one)), std::string());
    CB_CHECK(says(kC20, in_function("c = i;"), "'=' : conversion from 'int ' to 'char ', possible loss of data"));
    CB_CHECK(says(kCpp20, in_function("h(i);"), "'function' : conversion from 'int' to 'char', possible loss of data"));
    CB_CHECK(says(kCpp20, in_function("w = w + 1;"),
                  "'=' : conversion from 'const int' to 'unsigned short', possible loss of data"));
    CB_CHECK(says(kCpp20, in_function("w = i + u;"), "'=' : conversion from 'unsigned int' to"));
    CB_CHECK_EQ(numbers(kC20, in_function("c = 300;")), std::string("4305(3)"));
    CB_CHECK_EQ(numbers(kCpp20, in_function("c = 300;")), std::string("4305(3) 4309(3)"));
    CB_CHECK_EQ(numbers(kC20, in_function("u = -1;")), std::string("4245(3)"));
});

CB_TEST("front_warnings.numbers_that_may_be_cut_off_in_16_bits", [] {
    // There a long is longer than an int, an int is no longer than a short, and what is worked out of short numbers
    // stays short.
    for (const char* one : {"i = l;", "s = l;", "c = i;", "c = s;"})
        CB_CHECK_EQ(numbers(kC16, in_function(one)), std::string("4135(3)"));
    for (const char* one : {"u = i;", "i = u;", "w = w + 1;", "w = s >> 3;", "l = i;", "w |= l;"})
        CB_CHECK_EQ(numbers(kC16, in_function(one)), std::string());
    CB_CHECK_EQ(numbers(kC16, in_function("i = d;")), std::string("4051(3)"));
    CB_CHECK_EQ(numbers(kC16, in_function("f = d;")), std::string("4136(3)"));
    CB_CHECK_EQ(numbers(Compiler{800, Language::C, 3}, in_function("i = l; c = i;")),
                std::string("4135(3)")); // the one from an int is of level 4
});

CB_TEST("front_warnings.a_cast_between_a_pointer_and_a_number_that_are_not_as_long", [] {
    const std::string names = "typedef unsigned long D; char __far *t, *n, __far *q; void __far *v; unsigned a, b; unsigned short w; char __far m[4]; "
                              "struct S { int x; char r[4]; } __far *z; int (__far *p)(void);\n";
    const auto in = [&](const std::string& statement) { return names + "void t1(void) {\n" + statement + "\n}\n"; };
    for (const Compiler with : {kC16, kCpp16}) {
        CB_CHECK_EQ(numbers(with, in("a = (unsigned)(t - q);")), std::string());              // a difference is a number, as long
        CB_CHECK_EQ(numbers(with, in("v = (void __far *)((D)a << 16 | b);")), std::string()); // a long, not its right operand
        CB_CHECK_EQ(numbers(with, in("a = (unsigned)t;")), std::string("4305(3) 4759(3)"));
        CB_CHECK_EQ(numbers(with, in("a = (unsigned)z->r;")), std::string("4759(3)"));
        CB_CHECK_EQ(numbers(with, names + "unsigned k = (unsigned)(char __far *)m;"), std::string("4305(2)"));
        CB_CHECK(says(with, in("a = (unsigned)m;"), "'cast' : truncation from 'char [4]' to 'unsigned int '"));
        CB_CHECK(says(with, in("n = (char *)((D)a << 16 | b);"), "'cast' : truncation from 'unsigned long ' to 'char __near *'"));
        CB_CHECK(says(with, in("v = (void __far *)(a + w);"), "'cast' : conversion from 'unsigned short ' to 'void __far *' of greater size"));
        CB_CHECK(says(with, in("v = (void __far *)(a ? 1 : b);"), "conversion from 'const unsigned int ' to"));
    }
    CB_CHECK(says(kC16, in("a = (unsigned)p;"), "'cast' : truncation from 'int (__far __cdecl *)(void )' to 'unsigned int '"));
    CB_CHECK_EQ(numbers(kC16, names + "static void t1(void) { a = (unsigned)t; }\n"), std::string("4305(2) 4505(3)")); // (not made: its segment is not lost)
});

CB_TEST("front_warnings.conditions", [] {
    CB_CHECK_EQ(numbers(kC20, in_function("while (1) g(1);")), std::string("4127(3)"));
    CB_CHECK_EQ(numbers(kC16, in_function("while (1) g(1);")), std::string());
    CB_CHECK_EQ(numbers(kC16, in_function("do g(1); while (0);")), std::string("4127(3)"));
    CB_CHECK_EQ(numbers(kC20, in_function("for (;;) g(1);")), std::string());
    CB_CHECK_EQ(numbers(kC20, in_function("if (i = g(1)) g(2);")), std::string("4706(3)"));
    CB_CHECK_EQ(numbers(kC20, in_function("if ((i = g(1)) != 0) g(2);")), std::string());
    CB_CHECK_EQ(numbers(kC16, in_function("if (!(i = g(1))) g(2);")), std::string("4706(3)"));
    CB_CHECK_EQ(numbers(kC20, in_function("if (!(i = g(1))) g(2);")), std::string());
});

CB_TEST("front_warnings.statements_without_effect", [] {
    for (const char* one : {"i == 3;", "i;", "i + 1;", "(void)i;", "0;", "for (i; g(1);) ;"}) {
        CB_CHECK_EQ(numbers(kC20, in_function(one)), std::string("4705(3)"));
        CB_CHECK_EQ(numbers(kC40, in_function(one)), std::string());
    }
    for (const char* one : {"g(1);", "i++;", "g(1) + 1;", "i && g(1);", "(void)g(1);", ";"})
        CB_CHECK_EQ(numbers(kC20, in_function(one)), std::string());
});

CB_TEST("front_warnings.parameters_and_records", [] {
    CB_CHECK_EQ(numbers(kC20, "int f(int a, int b,\n int c)\n{\n return b;\n}\n"), std::string("4100(5) 4100(5)"));
    CB_CHECK_EQ(said(kC20, "int f(int a, int b, int c) { return b; }\n").words,
                std::string("'c' : unreferenced formal parameter\n'a' : unreferenced formal parameter\n"));
    CB_CHECK_EQ(numbers(kC20, "int f(int a) { return sizeof(a); }\n"), std::string("4100(1)"));
    CB_CHECK_EQ(numbers(kCpp20, "int f(int) { return 1; }\n"), std::string());
    CB_CHECK_EQ(numbers(kC20, "struct S { int a; union { int b; long c; }; };\n"), std::string("4201(1)"));
    CB_CHECK_EQ(numbers(kCpp20, "struct S { int a; union { int b; long c; }; };\n"), std::string());
    CB_CHECK_EQ(numbers(kCpp20, "struct S { int a; struct { int b; long c; }; };\n"), std::string("4201(1)"));
});

CB_TEST("front_warnings.functions_nobody_calls", [] {
    // (they are told of behind the last line)
    const std::string text = "struct A { A() {} ~A() {} int m() { return 1; } int operator+(int) { return 2; } "
                             "operator int() { return 3; }\n"
                             "  virtual int v() { return 4; } };\nstatic int alone() { return 5; }\n";
    CB_CHECK_EQ(numbers(kCpp20, text), std::string("4514(4) 4514(4) 4514(4) 4514(4) 4514(4) 4505(4)"));
    CB_CHECK_EQ(numbers(kCpp16, text), std::string("4505(4) 4505(4) 4505(4) 4505(4) 4505(4) 4505(4)"));
    CB_CHECK(said(kCpp20, text)
                 .words.starts_with(
                     "'A::A' : unreferenced inline function has been removed\n'A::~A' : unreferenced inline"));
    CB_CHECK(says(kCpp20, text, "'+' : unreferenced inline function"));
    CB_CHECK(says(kCpp20, text, "'operator`int'' : "));
    CB_CHECK(says(kCpp40, text, "'operator`int (void)'' : "));
    CB_CHECK_EQ(numbers(kCpp20, "struct A { int m(); };\ninline int A::m() { return 1; }\n"), std::string("4514(3)"));
});

CB_TEST("front_warnings.variables_without_a_value", [] {
    const auto of = [](Compiler with, const std::string& body) {
        const std::string text = "int g(int); void h(int*);\nint t(int k)\n{\n" + body + "\n}\n";
        with.language = Language::Cpp;
        const std::string in_cpp = numbers(with, text);
        with.language = Language::C;
        const std::string in_c = numbers(with, text);
        CB_CHECK_EQ(in_c, in_cpp);
        return in_c;
    };
    CB_CHECK_EQ(of(kC20, "int x;\nreturn x + k;"), std::string("4700(5)"));
    CB_CHECK_EQ(of(kC20, "int x; if (k) x = 1;\nreturn x;"), std::string("4701(5)"));
    CB_CHECK_EQ(of(kC16, "int x; if (k) x = 1;\nreturn x;"), std::string("4701(3)")); // at the function's {
    CB_CHECK_EQ(of(kC20, "int x; while (k--) x = k;\nreturn x;"), std::string("4701(5)"));
    CB_CHECK_EQ(of(kC20, "int x; switch (k) { case 1: x = 1; break; case 2: x = 3; }\nreturn x;"),
                std::string("4701(5)"));
    CB_CHECK_EQ(of(kC20, "int x; if (k && (x = g(1)) != 0) return x;\nreturn x;"), std::string("4701(5)"));
    for (const char* one :
         {"int x; if (k) x = 1; else x = 2; return x;", "int x; for (;;) { x = g(k); if (x) break; } return x;",
          "int x; if (k) x = 1; else return 2; return x;",
          "int x; switch (k) { case 1: x = 1; break; default: x = 3; } return x;",
          "int x; goto b; a: return x; b: x = k; goto a;", "int x; h(&x); return x + k;", "int x; x++; return k;",
          "int x; if (k) x = 1; x = x; return 0;", "int a[3]; return a[k];"})
        CB_CHECK_EQ(of(kC20, one), std::string());
});

CB_TEST("front_warnings.pragma_warning_holds_from_its_line_on", [] {
    const std::string text = "#pragma warning(disable:4100)\n"
                             "int a(int x) { return 1; }\n"
                             "#pragma warning(default:4100)\n"
                             "int b(int x) { return 1; }\n"
                             "#pragma warning(disable:4100)\n"
                             "int c(int x) {\n"
                             "#pragma warning(default:4100)\n"
                             "return 1; }\n"
                             "int d(int x) {\n"
                             "#pragma warning(disable:4100)\n"
                             "return 1; }\n";
    for (const Compiler& with : {kC16, kC20, kC40}) CB_CHECK_EQ(numbers(with, text), std::string("4100(4) 4100(8)"));

    // What is said of a function's code follows those that hold at its brace.
    const std::string use = "int e(void) { int x;\n#pragma warning(disable:4700)\nreturn x; }\n"
                            "int f(void)\n{ int x;\n#pragma warning(default:4700)\nreturn x; }\n"
                            "int g(void)\n#pragma warning(disable:4700)\n{ int x;\n#pragma warning(default:4700)\nreturn x; }\n";
    CB_CHECK_EQ(numbers(kC20, use), std::string("4700(3)"));

    // A level of its own, a short number, and what is wrong with the line itself.
    CB_CHECK_EQ(numbers({900, Language::C, 3}, "#pragma warning(3:100)\nint a(int x) { return 1; }\n"),
                std::string("4100(2)"));
    CB_CHECK_EQ(numbers(kC20, "#pragma warning(disable:4900)\n#pragma warning(never:4100)\n#pragma warning(push)\nint z;\n"),
                std::string("4616(1) 4615(2) 4612(3)"));
    CB_CHECK_EQ(numbers(kC40, "#pragma warning(disable:4900)\n#pragma warning(disable:5000)\nint z;\n"), std::string("4616(2)"));
    CB_CHECK_EQ(numbers(kC16, "#pragma warning(disable:99999)\nint z;\n"), std::string("4617(1)"));
});

CB_TEST("front_warnings.pragma_warning_holds_for_a_pragma_on_the_next_line", [] {
    const std::string text = "#pragma warning(disable:4068)\n"
                             "#pragma foo\n"
                             "#pragma warning(default:4068)\n"
                             "#pragma foo\n"
                             "int a(unsigned u, int i) { int x;\n"
                             "x = u == i;\n"
                             "#pragma warning(disable:4018)\n"
                             "#pragma foo\n"
                             "x = u == i;\n"
                             "return x; }\n";
    for (const Compiler& with : {kC16, kC20, kC40, kCpp16, kCpp20, kCpp40}) CB_CHECK_EQ(numbers(with, text), std::string("4068(4) 4018(6) 4068(8)"));
    for (const Compiler& with : {kCpp16, kCpp20, kCpp40})
        CB_CHECK_EQ(numbers(with, "struct A { A(); };\n#pragma warning(disable:4073)\n#pragma init_seg(lib)\nA a;\n"), std::string());
});

// Measured with some 4000 comparisons of 90 kinds of numbers for each compiler, in C and in C++.
CB_TEST("front_warnings.numbers_with_a_sign_beside_those_without", [] {
    const auto compared = [](const Compiler& with, const std::string& one) {
        return !numbers({with.version, with.language, 3}, "struct T { unsigned b : 3; int s : 3; unsigned char uc; }; enum E { e1 };\n"
                                                          "int f(unsigned char uc, unsigned short us, signed char sc, char c, short s, int i, long l, unsigned u, struct T t, enum E e, unsigned char *p) {\n"
                                                          "return (" + one + ") != u; }\n").empty();
    };
    for (const Compiler& with : {kC16, kC20, kC40, kCpp16, kCpp20, kCpp40}) {
        const bool is_16 = with.version == 800, is_cpp = with.language == Language::Cpp;
        for (const char* const one : {"uc", "us", "t.b", "t.uc", "*p", "uc++", "uc = 1", "i, uc", "(unsigned char)i", "5", "-1"}) CB_CHECK(!compared(with, one));
        for (const char* const one : {"sc", "c", "s", "i", "l", "t.s", "e", "uc + 1", "uc & 3", "-uc", "!u", "(short)uc", "(long)uc", "(long)u", "(int)c", "i ? uc : 3", "i ? uc : s", "i, (int)u"})
            CB_CHECK(compared(with, one));
        // An unsigned short is an int only where that is longer.
        for (const char* const one : {"us + 1", "us & 3", "~us", "i ? us : i"}) CB_CHECK_EQ(compared(with, one), !is_16);
        for (const char* const one : {"(int)uc", "(int)us", "(int)u", "(int)(int)uc", "(int)(u + 1)"}) CB_CHECK_EQ(compared(with, one), is_16);
        for (const char* const one : {"i ? uc : uc", "i ? c : uc", "i ? uc : 'a'", "i ? 'a' : uc"}) CB_CHECK_EQ(compared(with, one), !is_cpp);
        for (const char* const one : {"i ? us : us", "i ? us : s", "i ? c : us"}) CB_CHECK_EQ(compared(with, one), !is_cpp && !is_16);
    }
});

CB_TEST("front_warnings.those_of_the_preprocessor_come_in_the_order_of_the_file", [] {
    CB_CHECK_EQ(numbers(kC20, "int a(int x) { return 1; }\n#pragma warning(disable:4900)\nint b(int x) { return 1; }\n"),
                std::string("4100(1) 4616(2) 4100(3)"));
});

CB_TEST("front_warnings.the_end_of_a_function", [] {
    const std::string text = "void t(void) { int a; int b = 1; extern int e; static int s; { int c; } l: ; }\n"
                             "int w(void) { return; }\n"
                             "z() { }\n"
                             "int m(int n) { if (n) return 1; }\n";
    CB_CHECK_EQ(numbers(kC16, text), std::string("4102(1) 4101(1) 4101(1) 4033(2) 4035(2) 4035(3)"));
    CB_CHECK_EQ(numbers(kC20, text), std::string("4102(1) 4101(1) 4101(1) 4033(2) 4035(3)"));
    CB_CHECK(says(kC20, text, "'l' : unreferenced label"));
    CB_CHECK(says(kC20, text, "'c' : unreferenced local variable"));
    CB_CHECK(says(kC20, text, "'w' must return a value"));
    CB_CHECK(says(kC20, text, "'z' : no return value"));
    // Its size alone is no use of a variable; a value given to it is one.
    CB_CHECK_EQ(numbers(kC20, "int c(void) { int x; return sizeof(x); }\nint a(void) { int x; x = 1; return 2; }\n"), std::string("4101(1)"));
});

CB_TEST("front_warnings.declarations_that_declare_nothing", [] {
    const std::string text = "int;\nstruct { int a; };\nstruct s { int a; };\nenum { A };\nconst int k;\nchar *const p;\nextern const int e;\nint f(a) int a; { return a; }\n";
    CB_CHECK_EQ(numbers(kC16, text), std::string("4091(1) 4094(2) 4132(5) 4132(6) 4131(8)"));
    CB_CHECK_EQ(numbers(kC20, text), std::string("4094(2) 4132(5) 4132(6) 4131(8)"));
    CB_CHECK(says(kC16, text, "no symbols were declared"));
    CB_CHECK(says(kC16, text, "untagged 'struct' declared no symbols"));
    CB_CHECK(says(kC16, text, "'k' : const object should be initialized"));
    CB_CHECK_EQ(numbers(kC16, "\n"), std::string("4206(2)"));
    CB_CHECK_EQ(numbers(kC20, "\n"), std::string("4206(0)"));
    CB_CHECK_EQ(numbers(kC40, "\n"), std::string());
});

CB_TEST("front_warnings.pointers_and_calls_in_c", [] {
    const std::string with = "int i; char *p; int *q; const char *cp; long l; int f1(int); int none(void); int (*fp)(void);\nvoid t(void) {\n";
    CB_CHECK_EQ(numbers(kC16, with + "p = i;\np = q;\np = cp;\nf1(1, 2);\nnone(1);\nf1(p);\n}\n"),
                std::string("4047(3) 4049(4) 4090(5) 4020(6) 4087(7) 4047(8) 4024(8)"));
    CB_CHECK_EQ(numbers(kC20, with + "p = i;\np = q;\np = cp;\nf1(1, 2);\nnone(1);\nf1(p);\n}\n"),
                std::string("4047(3) 4133(4) 4090(5) 4020(6) 4087(7) 4047(8) 4024(8)"));
    CB_CHECK_EQ(numbers(kC40, with + "none(1);\n}\n"), std::string("4087(3)"));
    CB_CHECK(says(kC20, with + "p = q;\n}\n", "'=' : incompatible types - from 'int *' to 'char *'"));
    CB_CHECK(says(kC20, with + "f1(1, 2);\n}\n", "'f1' : too many actual parameters"));
});

CB_TEST("front_warnings.how_pragmas_and_directives_are_written", [] {
    CB_CHECK_EQ(numbers(kC16, "#pragma pack(pop)\n#pragma pack(push, 4)\n#pragma pack 2\n#pragma pack(2\n#pragma check_stack on\n#pragma function\n#pragma function(\n"
                              "#pragma optimize(\"g\", maybe)\n#pragma comment(foo)\n#pragma code_seg\n#pragma linesize(3)\nint z;\n"),
                std::string("4109(1) 4109(2) 4095(2) 4083(3) 4095(4) 4077(5) 4083(6) 4082(7) 4085(8) 4109(9) 4612(10) 4108(11)"));
    CB_CHECK_EQ(numbers(kC20, "#pragma pack(pop)\n#pragma linesize(3)\nint z;\n"), std::string("4161(1) 4068(2)"));
    CB_CHECK_EQ(numbers(kC20, "#ifndef X y\n#endif\n#define ONE(a) a\n#undef ONE junk\n#if 1 2\n#endif\nint z;\n"), std::string("4067(1) 4067(4) 4067(5)"));
    CB_CHECK(says(kC20, "#ifndef X y\n#endif\n", "unexpected characters following '#ifndef' directive - newline expected"));
    CB_CHECK(says(kC40, "#ifndef X y\n#endif\n", "unexpected tokens following pragma directive - expected a newline"));
});
