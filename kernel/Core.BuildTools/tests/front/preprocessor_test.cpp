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
    CB_CHECK_EQ(read("x\n#error no way  \n").said.at(0), "a.c(2) : fatal error C1189: #error :  no way");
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
    CB_CHECK(read_number(a, "1.5e3", {}).floating == 1500.0);
    CB_CHECK_EQ(a.diagnostics.errors(), std::size_t{0});
    CB_CHECK_EQ(kind(a, "08"), "<error>");
<<<<<<< HEAD
    CB_CHECK_EQ(kind(b, "4294967296"), "__int64");
=======
    CB_CHECK_EQ(kind(a, "1i64"), "<error>");
    CB_CHECK_EQ(kind(b, "4294967296"), "<error>");
>>>>>>> ede2a3f88
    CB_CHECK_EQ(read_characters(a, "\"a\\n\\x41\\101\\0\"", {}).bytes, std::string("a\nAA\0", 5));
    CB_CHECK_EQ(read_characters(a, "L\"a\"", {}).bytes, std::string("a\0", 2));
    CB_CHECK_EQ(value_of(a, read_characters(a, "'\\377'", {}), {}), std::int64_t{-1});
});
