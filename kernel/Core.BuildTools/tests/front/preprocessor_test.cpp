// The front end's preprocessor (build/front/preprocessor.hpp).
#include <map>
#include <string>
#include <vector>

#include "build/front/literals.hpp"
#include "build/front/preprocessor.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

struct Read {
    std::string text;
    std::vector<std::string> said;
    TokenList list;
};

Read read(const std::string& source, const std::map<std::string, std::string>& files = {}, Target target = Target::bits16()) {
    Unit unit(target);
    unit.diagnostics.set_warning_level(4);
    Preprocessor p(unit, [&](const std::string& path) -> std::optional<std::string> {
        const auto it = files.find(path);
        return it == files.end() ? std::nullopt : std::optional(it->second);
    }, {"inc"});
    Read out;
    try {
        out.list = p.run(source, "a.c");
        bool first = true;
        for (const Token& t : out.list.tokens) {
            if (t.is_end()) break;
            if (!first) out.text += ' ';
            first = false;
            if (t.kind == TokenKind::Pragma) {
                out.text += "#pragma";
                for (const Token& q : out.list.pragmas[t.value].tokens) out.text += " " + *q.text;
            } else {
                out.text += *t.text;
            }
        }
    } catch (const FatalError&) {
        out.text = "fatal";
    }
    for (const Diagnostic& d : unit.diagnostics.all()) out.said.push_back(unit.diagnostics.text_of(d));
    // (the names go with the unit)
    out.list = {};
    return out;
}

}  // namespace

CB_TEST("front_preprocessor.macros_are_replaced", [] {
    CB_CHECK_EQ(read("#define N 3\nint a[N];").text, "int a [ 3 ] ;");
    CB_CHECK_EQ(read("#define f(x, y) x+y*x\nf(1, (2, 3))").text, "1 + ( 2 , 3 ) * 1");
    CB_CHECK_EQ(read("#define f(x) <x>\n#define g f\ng(1) f (2) f\n(3) f + 1").text, "< 1 > < 2 > < 3 > f + 1");
    CB_CHECK_EQ(read("#define foo foo + bar\n#define bar foo\nfoo").text, "foo + foo");
    CB_CHECK_EQ(read("#define f(x) x\nf(f(f(1)))").text, "1");
    CB_CHECK_EQ(read("#define A B\n#define B A C\nA").text, "A C");
    CB_CHECK_EQ(read("#define N 1\n#undef N\nN").text, "N");
    CB_CHECK_EQ(read("#define E\n#define f() x\nE f() E").text, "x");
});

CB_TEST("front_preprocessor.texts_and_pastes", [] {
    CB_CHECK_EQ(read("#define s(x) #x\ns(a  +  \"b\\n\")").text, "\"a + \\\"b\\\\n\\\"\"");
    CB_CHECK_EQ(read("#define c(x) #@x\nc(a)").text, "'a'");
    CB_CHECK_EQ(read("#define p(x, y) x##y\n#define ab 7\np(a, b) p(1, 2) p(, z) p(+, =)").text, "7 12 z +=");
    CB_CHECK_EQ(read("#define p(x, y) q x##y\np(, b)").text, "q b");
    CB_CHECK_EQ(read("#define N 5\n#define p(x) N##x x\np(N)").text, "NN 5");
    CB_CHECK_EQ(read("#define L_(x) L##x\n#define W(x) L_(x)\nW(\"a\")").text, "L\"a\"");
});

CB_TEST("front_preprocessor.conditions", [] {
    CB_CHECK_EQ(read("#if 1\na\n#else\nb\n#endif\nc").text, "a c");
    CB_CHECK_EQ(read("#if 0\na\n#if 1\nx\n#else\ny\n#endif\n#elif 2 > 1\nb\n#elif 1\nq\n#else\nc\n#endif").text, "b");
    CB_CHECK_EQ(read("#define A 2\n#if defined(A) && !defined B && A*2 == 4\nyes\n#endif").text, "yes");
    CB_CHECK_EQ(read("#if -1 > 0u\nyes\n#endif\n#if 0xFFFF > 0\nalso\n#endif").text, "yes also");
    CB_CHECK_EQ(read("#if 1 || 1/0\nyes\n#endif").text, "yes");
    CB_CHECK_EQ(read("#if 0\ndon't say \"anything\n#nonsense\n#endif\nx").text, "x");
    CB_CHECK_EQ(read("#if 0 ? 1 : 2\nyes\n#endif").text, "yes");
    CB_CHECK_EQ(read("#if 1\na").text, "fatal");
    CB_CHECK_EQ(read("#endif").said.at(0), "a.c(1) : fatal error C1020: unexpected #endif");
    CB_CHECK_EQ(read("#if _MSC_VER >= 800 && defined(_M_I86SM)\nyes\n#endif").text, "yes");
    CB_CHECK_EQ(read("#ifdef _WIN32\nyes\n#endif", {}, Target::bits32()).text, "yes");
});

CB_TEST("front_preprocessor.numbers_in_conditions", [] {
    const auto holds = [](const std::string& condition, Target target) { return read("#if " + condition + "\n1\n#else\n0\n#endif", {}, target).text; };
    // 32-bit code counts in 64 bits
    for (const char* const yes : {"-1 > 2147483648", "0xFFFFFFFF + 1 == 0x100000000", "1 << 40 > 0", "0xFFFFFFFFFFFFFFFF > 0", "(1 << 64) == 0", "(-8 >> 70) == -1", "-1 / 2 == 0"}) CB_CHECK_EQ(holds(yes, Target::bits32()), "1");
    for (const char* const no : {"-1 > 0x7FFFFFFF", "-1 > 0x8000", "-1 > 4294967296"}) CB_CHECK_EQ(holds(no, Target::bits32()), "0");
    // 16-bit code in 32
    for (const char* const yes : {"-1 > 0x8000", "2147483648 > 0", "(1 << 32) == 1"}) CB_CHECK_EQ(holds(yes, Target::bits16()), "1");
    CB_CHECK_EQ(holds("-1 > 0x7FFFFFFF", Target::bits16()), "0");
});

CB_TEST("front_preprocessor.what_stands_behind_a_condition", [] {
    const Read r = read("#if FOO(1)\na\n#else\nb\n#endif\n#if !FOO(1)\nc\n#endif");
    CB_CHECK_EQ(r.text, "b c");
    CB_CHECK_EQ(r.said.at(0), "a.c(1) : warning C4067: unexpected characters following '#if/#elif' directive - newline expected");
    CB_CHECK_EQ(read("#if 1)\na\n#endif").said.at(0), "a.c(1) : fatal error C1012: unmatched parenthesis : missing '('");
    CB_CHECK_EQ(read("#if (1\na\n#endif").said.at(0), "a.c(1) : fatal error C1012: unmatched parenthesis : missing ')'");
});

CB_TEST("front_preprocessor.defined_out_of_a_macro", [] {
    const std::string start = "#define ONE 1\n#define A defined ONE\n#define B defined(ONE)\n#define C defined NONE\n#define D defined\n#define ID(x) x\n";
    const auto holds = [&](const std::string& condition) { return read(start + "#if " + condition + "\n1\n#else\n0\n#endif").text; };
    for (const char* const yes : {"A", "!C", "D(ONE)", "!B", "ID(defined ONE)", "defined(ONE)", "defined ONE && ONE"}) CB_CHECK_EQ(holds(yes), "1");
    for (const char* const no : {"B", "C", "ID(defined(ONE))"}) CB_CHECK_EQ(holds(no), "0");
    CB_CHECK_EQ(read("#if defined(3)\n#endif").said.at(0), "a.c(1) : error C2004: expected 'defined(id)'");
});

CB_TEST("front_preprocessor.groups_left_out_know_comments", [] {
    CB_CHECK_EQ(read("#if 0\nx /* y\n#else\n*/\na\n#endif\nz").text, "z");
    CB_CHECK_EQ(read("#if 0\ndon't /* y\n#else\na\n#endif\nz").text, "a z");
    CB_CHECK_EQ(read("#if 0\n// it /* b\n#else\na\n#endif\nz").text, "a z");
    CB_CHECK_EQ(read("#if 0\n\"q\" /* x\n#else\n*/\n#else\na\n#endif\nz").text, "a z");
    CB_CHECK_EQ(read("#if 0\n/* x */ #else\na\n#endif\nz").text, "a z");
});

CB_TEST("front_preprocessor.a_comment_put_together", [] {
    CB_CHECK_EQ(read("#define REM /##/\na REM b c\nd").text, "a d");
    CB_CHECK_EQ(read("#define REM /##/\n#define T(x) REM x\nT(a) b\nd").text, "d");
});

CB_TEST("front_preprocessor.assembly_of_one_line_in_braces", [] { CB_CHECK_EQ(read("{ __asm nop }; a; // b\nc").text, "{ __asm nop } ; a ; c"); });

CB_TEST("front_preprocessor.messages_and_time_stamps", [] {
    const Read r = read("#define S(x) #x\n#define V(x) S(x)\n#pragma message(__FILE__ \"(\" V(__LINE__) \")\")\n#pragma message \"no\"\n#pragma message(foo)");
    CB_CHECK_EQ(r.said.at(0), "a.c(3)");
    CB_CHECK_EQ(r.said.at(1), "a.c(4) : warning C4083: expected '('; found '\"no\"'");
    CB_CHECK_EQ(r.said.at(3), "a.c(5) : warning C4109: unexpected identifier 'foo'");
    CB_CHECK_EQ(read("#ifdef __TIMESTAMP__\nyes\n#endif").text, "yes");
    const std::string stamp = read("__TIMESTAMP__").text;
    CB_CHECK_EQ(stamp.size(), std::size_t{26});
    CB_CHECK_EQ(stamp[4], ' ');
});

CB_TEST("front_preprocessor.files", [] {
    const std::map<std::string, std::string> files{{"b.h", "b"}, {"inc/c.h", "#pragma once\nc"}, {"inc/sub/d.h", "#include \"e.h\"\n"}, {"inc/sub/e.h", "e __FILE__ __LINE__"}};
    CB_CHECK_EQ(read("#include \"b.h\"\n#include <c.h>\n#include <c.h>\nx", files).text, "b c x");
    CB_CHECK_EQ(read("#include <sub/d.h>", files).text, "e \"inc/sub/e.h\" 1");
    CB_CHECK_EQ(read("#define H <c.h>\n#include H", files).text, "c");
    CB_CHECK_EQ(read("#include <b.h>", files).said.at(0), "a.c(1) : fatal error C1083: Cannot open include file: 'b.h': No such file or directory");
    CB_CHECK_EQ(read("\n#line 40 \"z.y\"\n__LINE__ __FILE__").text, "40 \"z.y\"");
    CB_CHECK_EQ(read("# 7 \"z.y\"\n__LINE__").text, "7");
});

CB_TEST("front_preprocessor.lines_comments_and_pragmas", [] {
    CB_CHECK_EQ(read("a/* x\n*/b // c\nd").text, "a b d");
    CB_CHECK_EQ(read("ab\\\r\ncd __LINE__\n__LINE__").text, "abcd 2 3");
    CB_CHECK_EQ(read("#define N 1\n#pragma pack(N)\nx").text, "#pragma pack ( 1 ) x");
    CB_CHECK_EQ(read("a <<= b->c ... :>").text, "a <<= b -> c ... :>");
    CB_CHECK_EQ(read("x\n#error no way  \n").said.at(0), "a.c(2) : error C2189: #error :  no way");
    CB_CHECK_EQ(read("#error one\n#error two\n").said.size(), 2u);
    CB_CHECK_EQ(read("#pragma warning(disable: 4005)\n#define A 1\n#define A 2\n").said.size(), std::size_t{0});
    CB_CHECK_EQ(read("#define A 1\n#define A 2\n").said.size(), std::size_t{1});
});

CB_TEST("front_preprocessor.assembly_has_its_own_comments", [] {
    CB_CHECK_EQ(read("_asm {\n mov ax, 1 ; don't\n}\nx;").text, "_asm { mov ax , 1 } x ;");
    CB_CHECK_EQ(read("_asm int 3 ; so\ny; z;").text, "_asm int 3 y ; z ;");
    CB_CHECK_EQ(read("#define B _asm {\nx; y;").text, "x ; y ;");
    CB_CHECK_EQ(read("_asm {\n#define Q 1\nmov ax, Q ; a\n}\nx;").text, "_asm { mov ax , 1 } x ;");
});

CB_TEST("front_preprocessor.numbers_and_characters", [] {
    Unit a(Target::bits16()), b(Target::bits32());
    const auto kind = [](Unit& u, const char* text) { return text_of(u.types.basic(read_number(u, text, {}).type)); };
    CB_CHECK_EQ(kind(a, "32767"), "int");
    CB_CHECK_EQ(kind(a, "32768"), "long");
    CB_CHECK_EQ(kind(a, "0x8000"), "unsigned int");
    CB_CHECK_EQ(kind(a, "0x10000"), "long");
    CB_CHECK_EQ(kind(a, "0xFFFFFFFF"), "unsigned long");
    CB_CHECK_EQ(kind(b, "0x8000"), "int");
    CB_CHECK_EQ(kind(b, "2147483648"), "unsigned long");
    CB_CHECK_EQ(kind(b, "1ui64"), "unsigned __int64");
    CB_CHECK_EQ(kind(a, "1.5f"), "float");
    CB_CHECK_EQ(kind(a, "0x1e"), "int");
    CB_CHECK_EQ(read_number(a, "017", {}).integer, std::uint64_t{15});
    CB_CHECK(read_number(a, "1.5e3", {}).floating.to_double() == 1500.0);
    CB_CHECK_EQ(a.diagnostics.errors(), std::size_t{0});
    CB_CHECK_EQ(kind(a, "08"), "<error>");
    CB_CHECK_EQ(kind(a, "1i64"), "<error>");
    CB_CHECK_EQ(kind(b, "4294967296"), "__int64");
    CB_CHECK_EQ(read_characters(a, "\"a\\n\\x41\\101\\0\"", {}).bytes, std::string("a\nAA\0", 5));
    CB_CHECK_EQ(read_characters(a, "L\"a\"", {}).bytes, std::string("a\0", 2));
    CB_CHECK_EQ(value_of(a, read_characters(a, "'\\377'", {}), {}), std::int64_t{-1});
});

// L"\x83", L"\203" and the byte itself, as measured with 1.52c (each byte is widened; an escape beyond FFh is two characters), 2.0 and 4.0 (the code page).
CB_TEST("front_preprocessor.wide_characters_and_the_code_page", [] {
    Unit of_16(Target::bits16()), of_32(Target::bits32());
    const auto value = [](Unit& unit, const std::string& text) { return value_of(unit, read_characters(unit, text, {}), {}); };
    for (const char* const text : {"L'\\x83'", "L'\\203'", "L'\\x0083'", "L'\x83'"}) {
        CB_CHECK_EQ(value(of_16, text), std::int64_t{0x83});
        CB_CHECK_EQ(value(of_32, text), std::int64_t{0x192});
    }
    for (Unit* const unit : {&of_16, &of_32}) {
        CB_CHECK_EQ(value(*unit, "L'\\x81'"), std::int64_t{0x81});     // (the page has none there)
        CB_CHECK_EQ(value(*unit, "L'\\xe9'"), std::int64_t{0xE9});
        CB_CHECK_EQ(value(*unit, "L'\\x7f'"), std::int64_t{0x7F});
        CB_CHECK_EQ(read_characters(*unit, "\"\\x83\"", {}).bytes, std::string("\x83"));
    }
    CB_CHECK_EQ(value(of_32, "L'\\x80'"), std::int64_t{0x20AC});
    CB_CHECK_EQ(value(of_32, "L'\\x9f'"), std::int64_t{0x178});
    CB_CHECK_EQ(value(of_32, "L'\\x192'"), std::int64_t{0x192});
    CB_CHECK_EQ(value(of_32, "L'\\777'"), std::int64_t{0x1FF});
    CB_CHECK_EQ(value(of_16, "L'\\x192'"), std::int64_t{1});
    CB_CHECK_EQ(read_characters(of_16, "L\"\\x192\\400\"", {}).bytes, std::string("\1\0\x92\0\1\0\0\0", 8));
    CB_CHECK_EQ(read_characters(of_32, "L\"\\x192\\x92\"", {}).bytes, std::string("\x92\1\x19\x20", 4));
});

// A file whose whole text stands in one #ifndef is not opened again while the name is defined, and every other file is.
CB_TEST("front_preprocessor.a_guarded_file_is_read_once", [] {
    const auto times = [](const std::string& header, const std::string& source) {
        Unit unit(Target::bits32());
        int opened = 0;
        Preprocessor p(unit, [&](const std::string&) { ++opened; return std::optional(header); }, {"inc"});
        std::string text;
        for (const Token& t : p.run(source, "a.c").tokens)
            if (!t.is_end()) text += *t.text + " ";
        return std::to_string(opened) + ": " + text;
    };
    const std::string twice = "#include <h.h>\n#include <h.h>\n", guarded = "/* a */\n#ifndef H\n#define H\n#if 1\nx\n#else\ny\n#endif\n#endif /* H */\n";
    CB_CHECK_EQ(times(guarded, twice), "1: x ");
    CB_CHECK_EQ(times(guarded, "#include <h.h>\n#undef H\n#include <h.h>\n"), "2: x x ");
    CB_CHECK_EQ(times(guarded, "#define H\n" + twice), "1: ");
    CB_CHECK_EQ(times("#ifndef H\n#define H\nx\n#endif\ny\n", twice), "2: x y y ");
    CB_CHECK_EQ(times("y\n#ifndef H\n#define H\nx\n#endif\n", twice), "2: y x y ");
    CB_CHECK_EQ(times("#ifndef H\n#define H\nx\n#else\nz\n#endif\n", twice), "2: x z ");
    CB_CHECK_EQ(times("#ifndef H\n#define H\nx\n#endif\n#ifdef H\nz\n#endif\n", twice), "2: x z z ");
    CB_CHECK_EQ(times("#ifndef H\nx\n#endif\n", twice), "2: x x ");
    CB_CHECK_EQ(times("#define K\n#ifndef H\n#define H\nx\n#endif\n", twice), "2: x ");
});
