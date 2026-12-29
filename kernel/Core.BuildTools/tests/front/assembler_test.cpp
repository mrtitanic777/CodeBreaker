// The instructions of _asm (build/front/assembler.hpp). The bytes are those of Visual C++ 4.0.
#include <format>
#include <string>
#include <utility>

#include "build/front/assembler.hpp"
#include "build/front/cplusplus/cplusplus.hpp"
#include "build/front/parser.hpp"
#include "build/front/preprocessor.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

// The bytes of a function's _asm, and what was said.
std::pair<std::string, std::string> made(const std::string& body, bool short_jumps = true, const char* file = "a.c") {
    Unit unit(Target::bits32());
    const bool is_cpp = std::string_view(file) == "a.cpp";
    if (is_cpp) unit.target.language = Language::Cpp;
    Preprocessor before(unit, [](const std::string&) { return std::nullopt; });
    const auto cpp = is_cpp ? cplusplus::make_cpp_parts(unit, file, false) : nullptr;
    Parser parser(unit, before.run("struct r { int a; short b; struct { int d, e; } i; } g; int v, list[4]; char c; int f(int); enum { FIVE = 5 };\nstruct R { char k; short w[3]; long m; }; typedef struct { short x, y; } T[5]; enum E { one };\nvoid t(int x) { __asm {\n" + body + "\n} }\n", file), cpp.get());
    parser.parse_unit();
    std::string bytes, said;
    for (const ValueDeclaration* d : unit.defined)
        if (const auto* t = as<FunctionDeclaration>(d)) {
            std::vector<const AssemblyLine*> lines;
            for (const AssemblyLine& l : static_cast<const AssemblyStatement*>(t->body->statements.at(0))->lines) lines.push_back(&l);
            for (const std::uint8_t b : assemble(unit, lines, short_jumps).bytes) bytes += std::format("{}{:02X}", bytes.empty() ? "" : " ", b);
        }
    for (const Diagnostic& d : unit.diagnostics.all()) said += (said.empty() ? "" : " | ") + unit.diagnostics.text_of(d);
    return {bytes, said};
}

}  // namespace

CB_TEST("front_assembler.instructions_have_microsofts_bytes", [] {
    for (const auto& [text, bytes] : std::initializer_list<std::pair<const char*, const char*>>{
             {"mov eax, ebx", "8B C3"}, {"mov al, bl", "8A C3"}, {"add eax, 1", "83 C0 01"}, {"add eax, 1000", "05 E8 03 00 00"}, {"add ecx, 200", "81 C1 C8 00 00 00"},
             {"cmp ax, 3", "66 3D 03 00"}, {"add bx, 5", "66 83 C3 05"}, {"cmp bx, 0FFFFh", "66 81 FB FF FF"}, {"and eax, not 3", "83 E0 FC"}, {"mov v, eax", "A3 00 00 00 00"},
             {"mov v, 5", "C7 05 00 00 00 00 05 00 00 00"}, {"mov eax, [ebx+4]", "8B 43 04"}, {"mov eax, [ebx+400]", "8B 83 90 01 00 00"}, {"mov eax, [ebx+esi*4+8]", "8B 44 B3 08"},
             {"mov eax, [esi*4]", "8B 04 B5 00 00 00 00"}, {"mov eax, [ebp]", "8B 45 00"}, {"mov eax, [ecx+esp]", "8B 04 0C"}, {"mov eax, list[ebx*4]", "8B 04 9D 00 00 00 00"},
             {"mov eax, x", "8B 85 00 00 00 00"}, {"mov ax, [ebx].b", "66 8B 43 04"}, {"mov ecx, [ebx]g.i.e", "8B 4B 0C"}, {"push 5", "6A 05"}, {"push 500", "68 F4 01 00 00"},
             {"push offset v", "68 00 00 00 00"}, {"call f", "E8 00 00 00 00"}, {"call v", "FF 15 00 00 00 00"}, {"inc eax", "40"}, {"dec byte ptr [ebx]", "FE 0B"}, {"shl eax, 1", "C1 E0 01"},
             {"shr v, cl", "D3 2D 00 00 00 00"}, {"test al, 1", "A8 01"}, {"xchg eax, ebx", "93"}, {"xchg bl, al", "86 D8"}, {"imul ebx, 500", "69 DB F4 01 00 00"}, {"mov ax, ds", "66 8C D8"},
             {"mov eax, fs:[0]", "64 A1 00 00 00 00"}, {"rep movsd", "F3 A5"}, {"lock inc v", "F0 FF 05 00 00 00 00"}, {"mov eax, FIVE*2+1", "B8 0B 00 00 00"}, {"mov eax, SIZE list", "B8 10 00 00 00"},
             {"mov eax, LENGTH list", "B8 04 00 00 00"}, {"mov eax, TYPE g", "B8 10 00 00 00"}, {"mov eax, 'AB'", "B8 42 41 00 00"}, {"mov eax, SIZE g.i", "B8 18 00 00 00"}, {"mov ax, SIZE g.b", "66 B8 14 00"}, {"mov eax, SIZE list[4]", "B8 14 00 00 00"}, {"mov eax, 2 + TYPE f * 2", "B8 00 00 00 00"},
             {"mov eax, SIZE f", "B8 04 00 00 00"}, {"mov eax, 7 and 3 or 8", "B8 0B 00 00 00"}, {"mov eax, [5]", "B8 05 00 00 00"},
             {"movzx eax, word ptr v", "0F B7 05 00 00 00 00"}, {"cmpxchg [ebx], ecx", "0F B1 0B"}, {"mov eax, cr0", "0F 20 C0"}, {"out 20h, al", "E6 20"}, {"enter 8, 0", "C8 08 00 00"},
             {"fadd", "DE C1"}, {"fsub", "DE E9"}, {"fsub st(1), st", "DC E9"}, {"fsub st, st(3)", "D8 E3"}, {"fdivrp st(1), st", "DE F1"}, {"fstsw ax", "9B DF E0"}, {"fild v", "DB 05 00 00 00 00"},
             {"fld tbyte ptr [eax]", "DB 28"}, {"fcomp", "D8 D9"}, {"_emit 0x90", "90"},
             // nothing says a size
             {"mov [ebx], 5", "C6 03 05"}, {"push [ebx]", "FF 33"}, {"pop [ebx]", "66 8F 03"}, {"fld [ebx]", "D9 03"}, {"fst [ebx]", "DD 13"}, {"fadd [ebx]", "DC 03"}, {"fild [ebx]", "DF 03"},
             {"bt [ebx], 5", "66 0F BA 23 05"}, {"mov eax, f", "A1 00 00 00 00"},
         }) {
        const auto [ours, said] = made(text);
        CB_CHECK_EQ(std::string(text) + ": " + ours + said, std::string(text) + ": " + bytes);
    }
});

// (measured with Visual C++ 1.52c and 2.0: what is true is -1, and the marks bind as MASM's words do)
CB_TEST("front_assembler.constants_take_the_operators_of_c", [] {
    for (const auto& [text, value] : std::initializer_list<std::pair<const char*, const char*>>{
             {"(7 << 8) | ' '", "20 07"}, {"3 >> 1", "01 00"}, {"5 ^ 3", "06 00"}, {"~5", "FA FF"}, {"~1 + 2", "00 00"}, {"not 1 + 2", "00 00"}, {"~1 & 7", "06 00"}, {"9 / 2 % 3", "01 00"},
             {"5 < 6", "FF FF"}, {"6 lt 5", "00 00"}, {"5 ge 5", "FF FF"}, {"5 > 5", "00 00"}, {"5 ne 5", "00 00"}, {"5 == 5", "FF FF"}, {"6 & 3 == 3", "06 00"}, {"1 | 2 << 3", "11 00"}, {"1 + 2 << 3", "11 00"},
             {"1 ^ 3 | 2", "02 00"}, {"-7 >> 1", "FC FF"}, {"-7 % 4", "FD FF"}, {"1 << 2 + 1", "05 00"}, {"high 1234h", "12 00"}, {"low 1234h", "34 00"}, {"1 << 17 >> 16", "02 00"}}) {
        const auto [ours, said] = made(std::string("mov ax, ") + text);
        CB_CHECK_EQ(std::string(text) + ": " + ours + said, std::string(text) + ": 66 B8 " + value);
    }
    CB_CHECK(!made("mov eax, !5").second.empty());
});

CB_TEST("front_assembler.the_size_of_a_class_is_asked_for_by_its_name", [] {
    for (const auto& [name, bytes] : std::initializer_list<std::pair<const char*, const char*>>{{"SIZE R", "B8 0C 00 00 00"}, {"TYPE R", "B8 0C 00 00 00"}, {"LENGTH R", "B8 01 00 00 00"}, {"SIZE T", "B8 14 00 00 00"}, {"TYPE T", "B8 04 00 00 00"}, {"LENGTH T", "B8 05 00 00 00"}, {"SIZE E", "B8 04 00 00 00"}, {"SIZE R.m", "B8 14 00 00 00"}, {"SIZE R + 2", "B8 0E 00 00 00"}})
        CB_CHECK_EQ(std::string(name) + ": " + made(std::string("mov eax, ") + name, true, "a.cpp").first, std::string(name) + ": " + bytes);
    CB_CHECK(made("mov eax, SIZE R.w", true, "a.cpp").second.find("C2443") != std::string::npos);
    CB_CHECK_EQ(made("mov ax, 2 + SIZE R.w", true, "a.cpp").first, "66 B8 10 00");
    // (in C a tag is no name)
    CB_CHECK(!made("mov eax, SIZE R").second.empty());
});

CB_TEST("front_assembler.jumps_are_short_when_that_is_asked_for", [] {
    const std::string body = "jmp l1\nl0: nop\nloop L0\njne l0\nl1: jmp short l0";
    CB_CHECK_EQ(made(body).first, std::string("EB 05 90 E2 FD 75 FB EB F9"));
    CB_CHECK_EQ(made(body, false).first, std::string("E9 09 00 00 00 90 E2 FD 0F 85 F7 FF FF FF EB F5"));
    // (127 bytes are near enough, 128 are not)
    std::string far = "jmp l1";
    for (int i = 0; i < 127; ++i) far += "\nnop";
    CB_CHECK(made(far + "\nl1: nop").first.starts_with("EB 7F"));
    CB_CHECK(made(far + "\nnop\nl1: nop").first.starts_with("E9 80 00 00 00"));
});

CB_TEST("front_assembler.what_is_wrong_is_said", [] {
    CB_CHECK(made("mov eax, bl").second.find("C2443") != std::string::npos);
    CB_CHECK(made("mov eax").second.find("C2414") != std::string::npos);
    CB_CHECK(made("frob eax").second.find("C2400") != std::string::npos);
    CB_CHECK(made("mov eax, c").second.find("C2443") != std::string::npos);
    CB_CHECK(made("mov eax, [ebx].nothing").second.find("C2411") != std::string::npos);
    CB_CHECK(made("jmp nowhere").second.find("C2094") != std::string::npos);
});
