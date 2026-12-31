// The front end's parser for C (build/front/parser.hpp).
#include <string>

#include "build/front/parser.hpp"
#include "build/front/preprocessor.hpp"
#include "build/front/tree_text.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

struct Reading {
    Unit unit;
    explicit Reading(const std::string& source, Target target = Target::bits16()) : unit(target) {
        try {
            Preprocessor p(unit, [](const std::string&) { return std::nullopt; });
            Parser parser(unit, p.run(source, "a.c"));
            parser.parse_unit();
        } catch (const FatalError&) {
            // (it is among what was said)
        }
    }
    std::string said() const {
        std::string out;
        for (const Diagnostic& d : unit.diagnostics.all()) out += (out.empty() ? "" : " | ") + unit.diagnostics.text_of(d);
        return out;
    }
    const Declaration* find(const char* name) { return unit.file_scope->find(unit.arena.name(name)); }
    std::string type(const char* name) {
        const Declaration* const d = find(name);
        if (d == nullptr || !said().empty()) return "? " + said();
        return text_of(d->kind == DeclarationKind::Typedef ? static_cast<const TypedefDeclaration*>(d)->type : static_cast<const ValueDeclaration*>(d)->type, name);
    }
    // The first function's body.
    std::string body() {
        if (!said().empty()) return "? " + said();
        for (const ValueDeclaration* d : unit.defined)
            if (const auto* f = as<FunctionDeclaration>(d)) return text_of(f->body);
        return "?";
    }
    std::string first_value(const char* name) {
        const auto* v = as<VariableDeclaration>(find(name));
        return v == nullptr || !said().empty() ? "? " + said() : text_of(v->initializer);
    }
};

std::string type_of(const std::string& declaration, const char* name, Target target = Target::bits16()) { return Reading(declaration, target).type(name); }
std::string body_of(const std::string& source, Target target = Target::bits16()) { return Reading(source, target).body(); }
// The statement `text` in a function with some variables.
std::string in_function(const std::string& text, Target target = Target::bits16()) {
    const std::string q = target.is_16() ? "char _far *q; " : "char *q; ";
    return body_of(q + "struct S { int a; char b; struct { long c; }; int f : 3; }; void g(int, long); char c; unsigned char u; int i; long l; int *p; struct S s, *t; int a[4]; float r; double d; void f(void) {" + text + "}", target);
}

}  // namespace

CB_TEST("front_parser.where_a_member_is_is_a_constant", [] {
    const std::string record = "struct S { char a; int b; int c; char d[3]; };\n";
    CB_CHECK_EQ(type_of(record + "char v[(unsigned)&((struct S *)0)->c];", "v"), "char v[4]");
    CB_CHECK_EQ(type_of(record + "char v[(unsigned)&((struct S *)0)->c];", "v", Target::bits32()), "char v[8]");
    CB_CHECK_EQ(type_of(record + "char v[(unsigned)&((struct S _far *)0)->d[1]];", "v"), "char v[7]");
    CB_CHECK_EQ(type_of(record + "char v[(unsigned)(&((struct S *)0)->b) + 2];", "v"), "char v[4]");
    CB_CHECK_EQ(Reading(record + "struct S s; char v[(unsigned)&s.b];").said(), "a.c(2) : error C2057: expected constant expression");
});

// The compiler's own _alloca is __cdecl whatever the switches say, as Visual C++ 2.0 has it: malloc.h declares it so.
CB_TEST("front_parser.alloca_is_cdecl_with_every_switch", [] {
    const auto errors = [](const char* convention, const char* switches) {
        return Reading(std::string("void *") + convention + " _alloca(unsigned); int f(void) { char *p = _alloca(5); return p != 0; }", Target::of_switches(switches, Machine::Bits32)).said();
    };
    const std::string refused = "a.c(1) : error C2373: '_alloca' : redefinition; different type modifiers";
    for (const char* switches : {"", "/Gd", "/Gz", "/Gr"}) {
        CB_CHECK_EQ(errors("__cdecl", switches), "");
        CB_CHECK_EQ(errors("__stdcall", switches), refused);
        CB_CHECK_EQ(errors("", switches), std::string_view(switches) == "/Gz" || std::string_view(switches) == "/Gr" ? refused : "");
    }
});

// Decompiled C does not say what a pointer's function is called with, and has labels at the end of a block: a module rebuilt (/NF) takes both.
CB_TEST("front_parser.what_only_a_rebuild_takes", [] {
    const std::string pointer = "typedef int code(); char *__cdecl g(char *); code *p; void f(void) { p = g; }";
    const std::string compared = "typedef int code(); int __cdecl g(int); code *p; int f(void) { return p == g; }";
    const std::string label = "int f(int a) { switch (a) { case 0: break; case 1: } return 1; }";
    const std::string attributes = " C2152: '=' : pointers to functions with different attributes", nothing = " C2143: syntax error : missing ';' before '}'";
    const auto said = [](const std::string& text, const char* switches, Machine machine = Machine::Bits32) {
        const Reading r(text, Target::of_switches(switches, machine));
        return std::to_string(r.unit.diagnostics.errors()) + " " + r.said();
    };
    CB_CHECK(said(pointer, "/O1 /Gz").starts_with("1 a.c(1) : error" + attributes));
    CB_CHECK(said(pointer, "/NF /O1 /Gz").starts_with("0 a.c(1) : warning" + attributes));
    CB_CHECK(said(compared, "/O1 /Gz").starts_with("1 a.c(1) : error C2152: '=='"));
    CB_CHECK(said(compared, "/NF /O1 /Gz").starts_with("0 a.c(1) : warning C2152: '=='"));
    for (const Machine m : {Machine::Bits16, Machine::Bits32}) {
        CB_CHECK_EQ(said(label, "/O1", m), "1 a.c(1) : error" + nothing);
        CB_CHECK_EQ(said(label, "/NF /O1", m), "0 a.c(1) : warning" + nothing);
    }
});

CB_TEST("front_parser.what_c_only_warns_of", [] {
    const std::string f = "int *p; char *q; void *w; int f(void) { return (int)(p - q); }";
    CB_CHECK_EQ(Reading(f).said(), "a.c(1) : warning C4049: '-' : indirection to different types");
    CB_CHECK_EQ(Reading(f, Target::bits32()).said(), "a.c(1) : warning C4133: '-' : incompatible types - from 'char *' to 'int *'");
    CB_CHECK_EQ(Reading("int *p; void *w; int f(void) { return (int)(p - w); }").said(), "");
    CB_CHECK_EQ(Reading("void g(void); int h(void) { return g(); }").said(), "a.c(1) : warning C4070: return of a 'void' expression");
    CB_CHECK_EQ(Reading("void k(void) { return 1; }").said(), "a.c(1) : warning C4098: 'k' : 'void' function returning a value");
    CB_CHECK_EQ(Reading("extern int a[]; int n(void) { return sizeof a; }").said(), "a.c(1) : warning C4034: sizeof returns 0");
    CB_CHECK_EQ(Reading("char a[2] = \"abc\"; char d[3] = \"abc\";").said(), "a.c(1) : warning C4045: 'abc' : array bounds overflow");
});

CB_TEST("front_parser.declarators", [] {
    CB_CHECK_EQ(type_of("char _far *p;", "p"), "char _far *p");
    CB_CHECK_EQ(type_of("char _far *p, *q;", "q"), "char *q");
    CB_CHECK_EQ(type_of("char * _near p;", "p"), "char *_near p");
    CB_CHECK_EQ(type_of("int (*p[3])(int, char *);", "p"), "int (*p[3])(int, char *)");
    CB_CHECK_EQ(type_of("int (_far _pascal *p)(long);", "p"), "int (_far _pascal *p)(long)");
    CB_CHECK_EQ(type_of("typedef char _far *LPSTR; long _far _pascal f(LPSTR, unsigned);", "f"), "long _far _pascal f(char _far *, unsigned int)");
    CB_CHECK_EQ(type_of("typedef int (_far _pascal *FARPROC)(); FARPROC g(int (*h)(int), int a[4], int k(void));", "FARPROC"), "int (_far _pascal *FARPROC)()");
    CB_CHECK_EQ(type_of("int g(int (*h)(int), int a[4], int k(void));", "g"), "int g(int (*)(int), int *, int (*)(void))");
    CB_CHECK_EQ(type_of("void (*signal(int, void (*)(int)))(int);", "signal"), "void (*signal(int, void (*)(int)))(int)");
    CB_CHECK_EQ(type_of("int a[][3] = {1, 2, 3, 4};", "a"), "int a[2][3]");
    CB_CHECK_EQ(type_of("const unsigned long int x;", "x"), "const unsigned long x");
    CB_CHECK_EQ(type_of("_based(_segname(\"_CODE\")) char x[2];", "x"), "char x[2]");
    CB_CHECK_EQ(type_of("unsigned __int64 x;", "x", Target::bits32()), "unsigned __int64 x");
    CB_CHECK_EQ(type_of("int __stdcall f(int);", "f", Target::bits32()), "int _stdcall f(int)");
    CB_CHECK_EQ(type_of("int _pascal f(int); int _pascal f(a) int a; { return a; }", "f"), "int _pascal f(int)");
});

CB_TEST("front_parser.records", [] {
    const auto size = [](const char* text, Target target) {
        Reading r(text, target);
        const auto* v = as<ValueDeclaration>(r.find("x"));
        return v == nullptr || !r.said().empty() ? -1 : static_cast<int>(r.unit.types.size_of(v->type));
    };
    CB_CHECK_EQ(size("struct { char a; long b; char c; } x;", Target::bits16()), 8);
    CB_CHECK_EQ(size("struct { char a; long b; char c; } x;", Target::bits32()), 12);
    CB_CHECK_EQ(size("#pragma pack(1)\nstruct { char a; long b; } x;\n#pragma pack()\n", Target::bits16()), 5);
    CB_CHECK_EQ(size("#pragma pack(push, 1)\nstruct A { char a; long b; };\n#pragma pack(pop)\nstruct { struct A a; long b; } x;\n", Target::bits32()), 12);
    CB_CHECK_EQ(size("union { char a[3]; long b; } x;", Target::bits16()), 4);
    CB_CHECK_EQ(size("struct T { struct T *next; enum { A, B } e; } x;", Target::bits16()), 4);
    CB_CHECK_EQ(Reading("struct S x;struct S { int a; }; int f(struct Q *q) { return q->a; }").said(), "a.c(1) : error C2037: left of 'a' specifies undefined struct/union 'Q'");
});

CB_TEST("front_parser.conversions_are_there", [] {
    CB_CHECK_EQ(in_function("i = c + u;"), "{ (= i (+ (as 'int' (value c)) (as 'int' (value u)))); }");
    CB_CHECK_EQ(in_function("l = i;"), "{ (= l (as 'long' (value i))); }");
    CB_CHECK_EQ(in_function("c += l;"), "{ (+= 'long' c (value l)); }");
    CB_CHECK_EQ(in_function("i = p[2];"), "{ (= i (value (* (+ (value p) 2)))); }");
    CB_CHECK_EQ(in_function("a[i] = *a;"), "{ (= (* (+ (address a) (value i))) (value (* (address a)))); }");
    CB_CHECK_EQ(in_function("t->c = s.a;"), "{ (= (. (-> (value t) <unnamed>) c) (as 'long' (value (. s a)))); }");
    CB_CHECK_EQ(in_function("g((int)l, (long)i);"), "{ (call g (as 'int' (value l)) (as 'long' (value i))); }");
    CB_CHECK_EQ(in_function("i = p == 0 || !*q;"), "{ (= i (|| (== (value p) 0'int *') (! (value (* (value q)))))); }");
    CB_CHECK_EQ(in_function("d = r * 2;"), "{ (= d (as 'double' (* (value r) 2'float'))); }");
    CB_CHECK_EQ(in_function("((char *)p)++;"), "{ (x++ (* (as 'char **' (& p)))); }");
    CB_CHECK_EQ(in_function("q = (char *)p;"), "{ (= q (as 'char _far *' (as 'char *' (value p)))); }");
    CB_CHECK_EQ(in_function("i = p - a;"), "{ (= i (- (value p) (address a))); }");
});

CB_TEST("front_parser.constants_are_worked_out", [] {
    CB_CHECK_EQ(in_function("i = 3 * 4 + sizeof(int) - 1;"), "{ (= i 13); }");
    CB_CHECK_EQ(in_function("i = 0x7FFF + 1;"), "{ (= i -32768); }");
    CB_CHECK_EQ(in_function("l = 0x7FFF + 1;", Target::bits32()), "{ (= l 32768'long'); }");
    CB_CHECK_EQ(in_function("l = 40000u / 3;"), "{ (= l 13333'long'); }");
    CB_CHECK_EQ(in_function("i = -7 / 2; i = -7 % 2; i = -8 >> 1;"), "{ (= i -3); (= i -1); (= i -4); }");
    CB_CHECK_EQ(in_function("i = -1 < 0u; i = 1 ? 2 : 3; i = 'a';"), "{ (= i 0); (= i 2); (= i 97); }");
    CB_CHECK_EQ(in_function("d = 1.5 * 2; i = 2.9;"), "{ (= d 3'double'); (= i 2); }");
    CB_CHECK_EQ(Reading("int x[3 / 0];").said(), "a.c(1) : error C2124: divide or mod by zero");
});

CB_TEST("front_parser.statements", [] {
    CB_CHECK_EQ(in_function("for (i = 0; i < 4; i++) if (i) continue; else break;"), "{ for ((= i 0); (< (value i) 4); (x++ i)) if (value i) continue; else break; }");
    CB_CHECK_EQ(in_function("switch (c) { case 'a': case 300: i = 1; break; default: ; }"), "{ switch (as 'int' (value c)) { case 97: case 300: (= i 1); break; default: ; } }");
    CB_CHECK_EQ(in_function("do i--; while (i); while (1) goto x; x: return;"), "{ do (x-- i); while (value i); while 1 goto x; x: return; }");
    CB_CHECK_EQ(in_function("{ static int i = 3; int b[] = { 1, 2 }; char w[] = \"ab\"; }"), "{ { int i = 3; int b[2] = {0=1, 1=2}; char w[3] = \"ab.\"; } }");
    CB_CHECK_EQ(in_function("_asm { mov ax, i ; load\n add ax, 1 } _asm nop\n i = 1;"), "{ asm { mov ax, i; add ax, 1; } asm { nop; } (= i 1); }");
    CB_CHECK_EQ(in_function("__try { i = 1; __leave; } __except (1) { i = 2; } __try { } __finally { i = 3; }", Target::bits32()),
                "{ try { (= i 1); leave; } except 1 { (= i 2); } try { } finally { (= i 3); } }");
    CB_CHECK_EQ(Reading("int f(void) { goto x; }").said(), "a.c(1) : error C2094: label 'x' was undefined");
    CB_CHECK_EQ(Reading("int f(void) { break; }").said(), "a.c(1) : error C2043: illegal break");
});

CB_TEST("front_parser.a_cast_behind_two_signs", [] {
    CB_CHECK_EQ(Reading("int a; char *p; void f(void) { ++(char)a; --(int)a; ++(char)*p; }", Target::bits16()).said(), "");
    CB_CHECK(Reading("int a; void f(void) { ++ -a; }", Target::bits16()).said().find("C2105") != std::string::npos);
});

// Measured with 1.52c: an argument no parameter is declared for is a far pointer where data is far, but one to a function or with a base stays.
CB_TEST("front_parser.near_pointers_nobody_declares_a_parameter_for", [] {
    const auto body = [](const std::string& argument, const char* model) {
        return body_of("int __cdecl v(int, ...); int __cdecl o(); char __near *p, __far *q; int (__near *f)(void); void t(void) { v(1, " + argument + "); o(" + argument + "); }",
                       Target::of_switches(model, Machine::Bits16));
    };
    for (const char* const model : {"/AC", "/AL"}) {
        CB_CHECK_EQ(body("p", model), body("(char *)p", model));
        CB_CHECK(body("p + 1", model).find("as 'char *'") != std::string::npos);
        CB_CHECK(body("f", model).find("(as ") == std::string::npos);
    }
    for (const char* const model : {"/AS", "/AM"}) CB_CHECK(body("p", model).find("(as ") == std::string::npos);
    CB_CHECK_EQ(Reading("int v(int, ...); char __based(void) *b; void t(void) { v(1, b); }", Target::of_switches("/AL", Machine::Bits16)).said(),
                "a.c(1) : warning C4025: 'v' : based pointer passed to function with variable arguments: parameter 2");
});

CB_TEST("front_parser.first_values", [] {
    const auto value = [](const std::string& text) { return Reading("struct P { int x, y; }; struct R { struct P p, q; char n[4]; };" + text).first_value("v"); };
    CB_CHECK_EQ(value("struct R v = { 1, 2, { 3 }, \"ab\" };"), "{.p={.x=1, .y=2}, .q={.x=3}, .n=\"ab.\"}");
    CB_CHECK_EQ(value("struct P v[2] = { { 1, 2 }, 3, 4, };"), "{0={.x=1, .y=2}, 1={.x=3, .y=4}}");
    CB_CHECK_EQ(value("char *v[] = { \"a\", 0 };"), "{0=(address \"a.\"), 1=0'char *'}");
    CB_CHECK_EQ(value("char v[2] = { \"ab\" };"), "\"ab.\"");
    CB_CHECK_EQ(value("int w; int *v = &w + 1;"), "(+ (& w) 1)");
    CB_CHECK_EQ(value("union { long a; char b; } v = { 5 };"), "{.a=5'long'}");
    CB_CHECK_EQ(value("struct P v = { 1, 2, 3 };"), "? a.c(1) : error C2078: too many initializers");
});

CB_TEST("front_parser.functions", [] {
    CB_CHECK_EQ(body_of("int f(a, b) char a; float b; { return a; }"), "{ return (as 'int' (value a)); }");
    CB_CHECK_EQ(body_of("void f(void) { g(1, 'a', 1.0f); }", Target::bits16()), "{ (call g 1 97 (as 'double' 1'float')); }");
    CB_CHECK_EQ(body_of("int (f)(int a) { return a; }"), "{ return (value a); }");
    CB_CHECK_EQ(body_of("int (*f(int a))(void) { return 0; }"), "{ return 0'int (*)(void)'; }");
    CB_CHECK_EQ(Reading("int f(int a) { return a; } int f(int a) { return a; }").said(), "a.c(1) : error C2084: function 'f' already has a body");
    CB_CHECK_EQ(Reading("int f(int); void g(void) { f(); }").said(), "a.c(1) : error C2198: 'f' : too few actual parameters");
    CB_CHECK_EQ(Reading("long f(int); int f(int a) { return a; }").said(), "a.c(1) : error C2371: 'f' : redefinition; 'int f(int)' was declared as 'long f(int)'");
});

CB_TEST("front_parser.pragmas_hold_from_where_they_stand", [] {
    Reading r("void a(void), b(void);\n#pragma alloc_text(INIT, a)\n#pragma check_stack(off)\nvoid a(void) { }\n#pragma check_stack(on)\n#pragma code_seg(\"OTHER\")\nvoid b(void) { }\n#pragma comment(lib, \"x.lib\")\n");
    CB_CHECK_EQ(r.said(), "");
    const auto* a = as<FunctionDeclaration>(r.find("a"));
    const auto* b = as<FunctionDeclaration>(r.find("b"));
    CB_CHECK_EQ(*a->segment, "INIT");
    CB_CHECK_EQ(*b->segment, "OTHER");
    CB_CHECK(!a->options.checks_stack && b->options.checks_stack);
    CB_CHECK_EQ(r.unit.comments.at(0).text, "x.lib");
});

CB_TEST("front_parser.static_variables_know_their_block", [] {
    const Reading r("void f(void) { static int a; { { } } { static int b; } if (a) { a = 1; } { static int c; } } void g(void) { static int d; }");
    CB_CHECK_EQ(r.said(), std::string());
    std::string blocks;
    const auto walk = [&](const auto& self, const Statement* s) -> void {
        if (const auto* c = as<CompoundStatement>(s))
            for (const Statement* one : c->statements) self(self, one);
        if (const auto* d = as<DeclarationStatement>(s))
            for (const auto* one : d->declarations)
                if (const auto* v = as<VariableDeclaration>(one)) blocks += *v->name + std::to_string(v->block) + " ";
    };
    for (const ValueDeclaration* d : r.unit.defined)
        if (const auto* f = as<FunctionDeclaration>(d)) walk(walk, f->body);
    CB_CHECK_EQ(blocks, std::string("a1 b4 c6 d1 "));
});

CB_TEST("front_parser.a_constant_of_cpp_is_its_value", [] {
    Target cpp = Target::bits16();
    cpp.language = Language::Cpp;
    CB_CHECK_EQ(type_of("const int n = 5; int a[n];", "a", cpp), type_of("int a[5];", "a", cpp));
    CB_CHECK_EQ(type_of("const int n = 5; int a[n + 1];", "a", cpp), type_of("int a[6];", "a", cpp));
    CB_CHECK_EQ(Reading("const int n = 5; int f(int x) { switch (x) { case n: return 1; } return *&n; }", cpp).said(), std::string());
    CB_CHECK(Reading("const int n = 5; int a[n];").said().find("error") != std::string::npos);     // (not in C)
});

CB_TEST("front_parser.interrupt_is_part_of_a_functions_type", [] {
    const auto is_interrupt = [](const std::string& source, const char* name) {
        const Reading r(source);
        for (const Declaration* d : r.unit.file_scope->all()) {
            const auto* v = as<ValueDeclaration>(d);
            if (v == nullptr || *v->name != name) continue;
            const Type* t = v->type.type;
            if (const auto* p = as<PointerType>(t)) t = p->to.type;
            const auto* f = as<FunctionType>(t);
            return f != nullptr && f->is_interrupt && r.said().empty();
        }
        return false;
    };
    CB_CHECK(is_interrupt("void _far _interrupt h(void);", "h"));
    CB_CHECK(is_interrupt("void (_far _interrupt *p)(void);", "p"));
    CB_CHECK(is_interrupt("typedef void _interrupt _far H(void); H *p;", "p"));
    CB_CHECK(is_interrupt("void _far _interrupt h(void); void _far h(void) { }", "h"));
    CB_CHECK(!is_interrupt("void (_far *p)(void);", "p"));
});

CB_TEST("front_parser.statements_know_where_they_end", [] {
    const Reading r("int f(int a) {\n  if (a)\n    a =\n      2;\n  else {\n    a++;\n  }\n  return a +\n    1;\n}\n");
    CB_CHECK_EQ(r.said(), std::string());
    const auto* f = as<FunctionDeclaration>(r.unit.defined.at(0));
    const auto& all = f->body->statements;
    const auto* i = as<IfStatement>(all.at(0));
    CB_CHECK(i != nullptr && i->at.line == 2 && i->then->at.line == 3 && i->then->end.line == 4 && i->at_else.line == 5 && i->otherwise->end.line == 7 && i->end.line == 7);
    CB_CHECK(all.at(1)->at.line == 8 && all.at(1)->end.line == 9);
});

// (measured with Visual C++ 1.52c, 2.0 and 4.0)
CB_TEST("front_parser.constants_shifted_by_their_width_and_more", [] {
    const auto value = [](const std::string& e, Target target) { return Reading("enum { V = (" + e + ") + 100 }; char v[V];", target).type("v"); };
    const Target small = Target::bits16(), flat = Target::bits32();
    CB_CHECK_EQ(value("3 << 16", small), std::string("char v[100]"));
    CB_CHECK_EQ(value("3 << 32", small), std::string("char v[103]"));
    CB_CHECK_EQ(value("-5 >> 17", small), std::string("char v[99]"));
    CB_CHECK_EQ(value("3 << 33", flat), std::string("char v[100]"));
    CB_CHECK_EQ(value("-5 >> 33", flat), std::string("char v[99]"));
});

CB_TEST("front_parser.constants_of_more_than_32_bits", [] {
    Reading flat("char v[sizeof(864000000000) + (-1 < 5000000000) + 2 * (-1 < 5000000000u)];", Target::bits32());
    CB_CHECK_EQ(flat.type("v"), std::string("char v[9]"));
    CB_CHECK(Reading("long v = 5000000000;", Target::bits16()).said().find("C2177") != std::string::npos);
    CB_CHECK(Reading("int v = 18446744073709551616;", Target::bits32()).said().find("C2177") != std::string::npos);
});
