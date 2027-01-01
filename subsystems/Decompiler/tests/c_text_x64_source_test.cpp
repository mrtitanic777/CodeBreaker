// decompile/c_text_x64_source.cpp: a 64-bit C program's functions with the header they need.
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/testing.hpp"
#include "decompile/c_text.hpp"

using namespace cb;
using namespace cb::decompile;

CB_TEST("decompile.c_text_x64_source.a_function_that_returns_nothing_is_void_unless_its_value_is_taken", [] {
    OrderedMap<std::string, std::string> texts;
    texts.insert_or_assign("quiet", "uint8 quiet(void)\n\n{\n  return;\n}");
    texts.insert_or_assign("asked", "uint8 asked(void)\n\n{\n  return;\n}");
    texts.insert_or_assign("caller", "int4 caller(int4 a)\n\n{\n  quiet();\n  if (a == 0) {\n    quiet();\n  }\n  else quiet();\n  return asked();\n}");
    c_text::ModuleX64 m;
    m.made = translate::l2::Made::of("t.exe", "typedef int int4;\nuint8 quiet();\nuint8 asked();\nint4 caller();\n", texts, std::vector<std::string>{"quiet", "asked", "caller"});
    m.novalue = {"quiet", "asked"};
    OrderedMap<std::string, std::string> all = texts;
    all.insert_or_assign("lost", "void lost(void)\n\n{\n  (*UNRECOVERED_JUMPTABLE)();\n}");
    const c_text::SourceX64 s = c_text::source_x64(m, all, {"quiet", "lost", "asked", "caller"});
    CB_CHECK(s.texts.at("quiet").starts_with("void quiet(void)"));
    CB_CHECK(s.texts.at("asked").starts_with("uint8 asked(void)"));
    CB_CHECK_EQ(s.header, std::string("typedef int int4;\nvoid quiet();\nuint8 asked();\nint4 caller();\n"));
    CB_CHECK(s.order == (std::vector<std::string>{"quiet", "lost", "asked", "caller"}));   // (none is lost: what has no C is there, and said)
    CB_CHECK(s.left == (std::set<std::string>{"lost"}));
});

CB_TEST("decompile.c_text_x64_source.a_stub_of_a_system_call_is_assembly", [] {
    const std::uint8_t other[] = {0x49, 0x89, 0xCA, 0xB8, 0x15, 0, 0, 0, 0x0F, 0x05, 0xC3}, masm[] = {0x4C, 0x8B, 0xD1, 0xB8, 0x10, 1, 0, 0, 0x0F, 0x05, 0xC3};
    CB_CHECK_EQ(c_text::system_call_procedure("ask", ByteView(other, sizeof other)),
                std::string("ask PROC\n    db 049h, 089h, 0CAh    ; mov r10, rcx\n    mov eax, 21\n    syscall\n    ret\nask ENDP\n"));
    CB_CHECK_EQ(c_text::system_call_procedure("ask", ByteView(masm, sizeof masm)), std::string("ask PROC\n    mov r10, rcx\n    mov eax, 272\n    syscall\n    ret\nask ENDP\n"));
    const std::uint8_t more[] = {0xBA, 3, 0, 0, 0, 0xB8, 0x15, 0, 0, 0, 0x0F, 0x05, 0xC3};   // (it sets an argument of its own: no stub)
    CB_CHECK_EQ(c_text::system_call_procedure("f", ByteView(more, sizeof more)), std::string());
});

CB_TEST("decompile.c_text_x64_source.a_call_with_other_arguments_than_the_definition_still_compiles", [] {
    OrderedMap<std::string, std::string> texts;
    texts.insert_or_assign("two", "int4 two(int4 a,int4 b)\n\n{\n  return a + b;\n}");
    texts.insert_or_assign("caller", "int4 caller(void)\n\n{\n  return two(two(1,2)) + two((3,4),5) + other(\"two(\");\n}");
    c_text::ModuleX64 m;
    m.made = translate::l2::Made::of("t.exe", "typedef int int4;\n", texts, std::vector<std::string>{"two", "caller"});
    const c_text::SourceX64 s = c_text::source_x64(m, texts, {"two", "caller"});
    CB_CHECK_EQ(s.texts.at("two"), texts.at("two"));
    CB_CHECK_EQ(s.texts.at("caller"), std::string("int4 caller(void)\n\n{\n  return ((int4 (*)())two)(two(1,2)) + two((3,4),5) + other(\"two(\");\n}"));
});
