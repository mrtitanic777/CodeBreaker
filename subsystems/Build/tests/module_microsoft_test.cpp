// A 32-bit module's second build (module_microsoft.cpp): the assembly in MASM's spelling, the header as Microsoft's compilers take it, the
// import table as an object, and which tools a version of LINK stands for.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build/module_microsoft.hpp"
#include "build/resources.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "formats/pe.hpp"
#include "symbols/libraries/coff.hpp"

namespace {

namespace microsoft = cb::build::module::microsoft;
namespace coff = cb::symbols::libraries::coff;

}  // namespace

CB_TEST("build.module_microsoft.a_function_whose_c_leaves_out_its_result_is_found", [] {
    CB_CHECK(microsoft::leaves_out_its_result("#include \"m.h\"\n\nint __cdecl sub_004B28(int4 a1)\n\n{\n  LocalAlloc(0x40,a1);\n  return;\n}\n"));
    CB_CHECK(microsoft::leaves_out_its_result("#include \"m.h\"\n\nint4 \nsub_009820\n          (int4 a1)\n\n{\n  if (a1) return ;\n  return 1;\n}\n"));
    CB_CHECK(microsoft::leaves_out_its_result("void * sub_001000(void)\n{\n  return;\n}\n"));
    CB_CHECK(!microsoft::leaves_out_its_result("#include \"m.h\"\n\nvoid __cdecl sub_001000(int4 a1)\n\n{\n  return;\n}\n"));
    CB_CHECK(!microsoft::leaves_out_its_result("static void\nsub_001000(int4 a1)\n\n{\n  return;\n}\n"));
    CB_CHECK(!microsoft::leaves_out_its_result("int4 sub_001000(int4 a1)\n{\n  no_return(a1);\n  return a1;\n}\n"));
});

CB_TEST("build.module_microsoft.a_function_goes_to_the_section_it_was_in", [] {
    CB_CHECK_EQ(microsoft::in_section("#include \"m.h\"\n\nint f(void)\n{\n}\n", "_INIT"), std::string("#include \"m.h\"\n#pragma code_seg(\"_INIT\")\n\nint f(void)\n{\n}\n"));
    CB_CHECK_EQ(microsoft::in_section("int f(void);\n", "_INIT"), std::string("#pragma code_seg(\"_INIT\")\nint f(void);\n"));
});

CB_TEST("build.module_microsoft.a_linked_file_has_the_rights_of_the_originals_sections", [] {
    // a file of headers alone: its sections by name and rights, 1000h apart, and where its imports are
    const auto file = [](const std::vector<std::pair<std::string, std::uint32_t>>& sections, std::uint32_t imports) {
        cb::Bytes b(0x400 + 0x200 * sections.size(), 0);
        const auto put = [&](std::size_t at, std::uint32_t v, int n) { for (int k = 0; k < n; ++k) b[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(v >> (8 * k)); };
        put(0, 0x5A4D, 2), put(60, 0x40, 4), put(0x40, 0x4550, 4), put(0x44, 0x14C, 2), put(0x46, static_cast<std::uint32_t>(sections.size()), 2), put(0x54, 0xE0, 2), put(0x56, 0x2102, 2);
        put(0x58, 0x10B, 2), put(0x58 + 28, 0xBFF60000, 4), put(0x58 + 32, 0x1000, 4), put(0x58 + 36, 0x200, 4);
        put(0x58 + 56, 0x1000 * static_cast<std::uint32_t>(sections.size() + 1), 4), put(0x58 + 60, 0x400, 4), put(0x58 + 92, 16, 4), put(0x58 + 104, imports, 4), put(0x58 + 108, 0x28, 4);
        for (std::size_t n = 0; n < sections.size(); ++n) {
            const std::size_t row = 0x138 + 40 * n;
            for (std::size_t k = 0; k < sections[n].first.size(); ++k) b[row + k] = static_cast<std::uint8_t>(sections[n].first[k]);
            put(row + 8, 0x200, 4), put(row + 12, static_cast<std::uint32_t>(0x1000 * (n + 1)), 4), put(row + 16, 0x200, 4), put(row + 20, static_cast<std::uint32_t>(0x400 + 0x200 * n), 4);
            put(row + 36, sections[n].second, 4);
        }
        return b;
    };
    const auto rights = [&](const std::vector<std::pair<std::string, std::uint32_t>>& ours, const cb::Bytes& original) {
        std::vector<std::uint32_t> out;
        for (const auto& s : cb::formats::pe::Image::parse(microsoft::with_rights_of(file(ours, 0), cb::formats::pe::Image::parse(original))).sections()) out.push_back(s.characteristics);
        return out;
    };
    // USER32's: the imports shared and only read; the program's data stays as the build made it
    CB_CHECK(rights({{".text", 0x60000020}, {".data", 0xC0000040}, {".idata", 0xC0000040}, {".rsrc", 0xC0000040}},
                    file({{".text", 0x60000020}, {".data", 0xD0000040}, {".idata", 0x50000040}, {".rsrc", 0x40000040}}, 0x3000)) ==
             std::vector<std::uint32_t>{0x60000020, 0xC0000040, 0x50000040, 0x40000040});
    // imports the original has among its shared code, and exports of our own
    CB_CHECK(rights({{".text", 0x60000020}, {".idata", 0xC0000040}, {".edata", 0x40000040}}, file({{".text", 0x70000020}}, 0x1010)) ==
             std::vector<std::uint32_t>{0x70000020, 0x50000040, 0x40000040});
    // a driver's code and data are never paged out
    CB_CHECK(rights({{".text", 0x60000020}, {".data", 0xC0000040}, {".bss", 0xC0000080}}, file({{".text", 0x68000020}, {".data", 0xC8000040}}, 0)) ==
             std::vector<std::uint32_t>{0x68000020, 0xC8000040, 0xC8000080});
});

CB_TEST("build.module_microsoft.a_section_of_masms_is_marked_as_code", [] {
    const cb::Bytes was = microsoft::import_object({{"KERNEL32.dll", {{"CloseHandle", 12, {"_CloseHandle@4"}}}}}, {"_CloseHandle@4"});
    const coff::Object before = coff::Object::parse(was), after = coff::Object::parse(microsoft::marked_as_code(was, ".idata$5"));
    CB_CHECK_EQ(before.sections().size(), after.sections().size());
    std::size_t marked = 0;
    for (std::size_t n = 0; n < std::min(before.sections().size(), after.sections().size()); ++n) {
        const bool it = before.sections()[n].name == ".idata$5";
        marked += it ? 1 : 0;
        CB_CHECK_EQ(after.sections()[n].chars, it ? 0x60300020u : before.sections()[n].chars);
    }
    CB_CHECK_EQ(marked, std::size_t{1});
});

CB_TEST("build.module_microsoft.an_instruction_as_masm_writes_it", [] {
    const std::vector<std::pair<std::string_view, std::string_view>> lines = {
        {"    mov_ eax, ecx", "    mov eax, ecx"},
        {"    mov eax, dword [fs:0]", "    mov eax, DWORD PTR fs:[0]"},
        {"    mov dword [(_codebreaker_data_3+0x1c)], strict dword 0xa0", "    mov DWORD PTR [_codebreaker_data_3+1Ch], 0A0h"},
        {"    push dword (_codebreaker_data_3+0x1c)", "    push OFFSET _codebreaker_data_3+1Ch"},
        {"    push dword [esp + 0x8]", "    push DWORD PTR [esp + 8h]"},
        {"    lea ecx, [dword ebp - 0x140]", "    lea ecx, DWORD PTR [ebp - 140h]"},
        {"    call dword [__imp__codebreaker_import_3]", "    call DWORD PTR [__imp__codebreaker_import_3]"},
        {"    call _sub_001000@16", "    call _sub_001000@16"},
        {"    jmp near L7eca1588", "    jmp NEAR PTR L7eca1588"},
        {"    call _codebreaker_data_4+0x10e", "    call NEAR PTR _codebreaker_data_4+10Eh"},
        {"    call dword [_codebreaker_data_4+0x3aa8]", "    call DWORD PTR [_codebreaker_data_4+3AA8h]"},
        {"    jne short L7eca1588", "    jne SHORT L7eca1588"},
        {"    lea ebx, [ebp + eax - 0x10]", "    lea ebx, DWORD PTR [ebp + eax*1 - 10h]"},
        {"    mov eax, dword [esi + eax*4 + 0x10]", "    mov eax, DWORD PTR [esi + eax*4 + 10h]"},
        {"    jmp dword [nosplit eax*4 + D7eca1588]", "    jmp DWORD PTR [eax*4 + D7eca1588]"},
        {"    mov eax, dword [0x7ffe0000]", "    mov eax, DWORD PTR ds:[7FFE0000h]"},
        {"    dd L7eca1588", "    dd OFFSET L7eca1588"},
        {"    dd 0x10", "    dd 10h"},
        {"    db   'a;b', 000h ; a text", "    db 'a;b', 000h"},
        {"    db 0xc7,0x44,0x00", "    db 0C7h, 44h, 00h"},
        {"    rep movsd", "    rep movsd"},
        {"    fadd st1", "    fadd st, st(1)"},
        {"    faddp st1", "    faddp st(1), st"},
        {"    fstp st0", "    fstp st(0)"},
        {"    fld qword [ebp - 0x8]", "    fld QWORD PTR [ebp - 8h]"},
        {"    imul esi, dword [bp + di + 0x74], 0x10", "    db 67h\r\n    imul esi, DWORD PTR [ebx + 74h], 10h"},
        {"    int3", "    int 3"},
        {"    aam 2", "    db 0D4h, 2"},
        {"    aam", "    aam"},
        {"    salc", "    db 0D6h"},
        {"    db L7eca1588-($+1)", "    db L7eca1588-$-1"},
        {"    mov eax, dword [esi - (0x10 - 0x4)]", "    mov eax, DWORD PTR [esi - 10h + 4h]"},
        {"    lsl eax, word [eax]", "    lsl eax, DWORD PTR [eax]"},
        {"    lar ecx, dx", "    lar ecx, edx"},
        {"    emms", "    db 0Fh, 77h"},
        {"    movq mm7, qword [_codebreaker_data_3+0x60d8]", "    db 00Fh, 06Fh, 03Dh\r\n    dd OFFSET _codebreaker_data_3+060D8h"},
        {"    movq mm0, qword [esp + ebp + 0x104]", "    db 00Fh, 06Fh, 084h, 02Ch, 004h, 001h, 000h, 000h"},
        {"    movq qword [esi], mm1", "    db 00Fh, 07Fh, 00Eh"},
        {"    movd mm2, dword [ebp - 0x4]", "    db 00Fh, 06Eh, 055h, 0FCh"},
        {"    movd eax, mm3", "    db 00Fh, 07Eh, 0D8h"},
        {"    paddw mm1, qword [ebp]", "    db 00Fh, 0FDh, 04Dh, 000h"},
        {"    psubw mm5, mm6", "    db 00Fh, 0F9h, 0EEh"},
        {"    psraw mm4, 0x3", "    db 00Fh, 071h, 0E4h\r\n    db 3h"},
        {"    add bl, al", "    db 000h, 0C3h"},
        {"    add_ bl, al", "    add bl, al"},
        {"    mov cx, dx", "    db 66h, 089h, 0D1h"},
        {"    cmp ax, strict word 0x8", "    db 66h, 03Dh\r\n    dw 8h"},
        {"    cmp word [ebp + 0xc], strict word 0xffff", "    db 066h, 081h, 07Dh, 00Ch\r\n    dw 0FFFFh"},
        {"    add ecx, strict dword 0x1", "    db 081h, 0C1h\r\n    dd 1h"},
        {"    push strict dword 0x1", "    db 68h\r\n    dd 1h"},
        {"    push strict word 0", "    db 66h, 68h\r\n    dw 0"},
        {"    push word [ebp + 0x8]", "    push WORD PTR [ebp + 8h]"},
        {"    push word 0x5", "    db 66h, 68h\r\n    dw 5h"},
        {"    mov eax, strict dword 0x1", "    mov eax, 1h"},
        {"    cmp eax, strict dword _codebreaker_data_3", "    cmp eax, OFFSET _codebreaker_data_3"},
        {"    pand mm0, qword [eax*8 + _codebreaker_data_3]", "    db 00Fh, 0DBh, 004h, 0C5h\r\n    dd OFFSET _codebreaker_data_3"},
        {"    fcmovne st0, st6", "    db 0DBh, 0CEh"},
        {"    fcmovbe st0, st1", "    db 0DAh, 0D1h"},
        {"    movzx dx, word [ebp - 0x4]", "    db 66h\r\n    movzx edx, WORD PTR [ebp - 4h]"},
        {"    movzx edx, word [ebp - 0x4]", "    movzx edx, WORD PTR [ebp - 4h]"},
        {"    movsx dx, byte [ebp - 0x4]", "    movsx dx, BYTE PTR [ebp - 4h]"},
        {"    mov word [ebp - 0x4], cs", "    mov DWORD PTR [ebp - 4h], cs"},
        {"    mov ds, word [ebp - 0x4]", "    mov ds, DWORD PTR [ebp - 4h]"},
        {"    mov word [ebp - 0x4], cx", "    mov WORD PTR [ebp - 4h], cx"},
        {"    movups xmm2, oword [ecx]", "    db 0Fh\r\n    adc BYTE PTR [ecx], dl"},
        {"    movups oword [ecx], xmm2", "    db 0Fh\r\n    adc DWORD PTR [ecx], edx"},
        {"    org $-0x2", "    org $-2h"},
        {"L7eca1588:", "L7eca1588:"},
    };
    for (const auto& [nasm, masm] : lines) CB_CHECK_EQ(microsoft::masm_line(nasm), std::string(masm));
});

CB_TEST("build.module_microsoft.the_header_for_microsofts_compilers", [] {
    const std::string header =
        "#ifdef CODEBREAKER_DEFINES_SHARED\n#define CODEBREAKER_IN_CODE __based(__segname(\"_CODE\"))\n#else\n#define CODEBREAKER_IN_CODE\n#endif\n"
        "typedef unsigned long long uint8;\n#define LOW(x) ((x) & 0xFFULL)\n"
        "int4 sub_002000(int4 self,int4 a1);\n#pragma aux sub_002000 \"_*\" parm routine [ecx] value [eax] modify [eax ecx edx];\n"
        "int4 sub_003000(int4 self);\n#pragma aux sub_003000 \"_*\" parm routine [ecx] value [eax] modify [eax ecx edx];\n"
        "float sub_003500(int4 self);\n#pragma aux sub_003500 \"_*\" parm routine [ecx] modify [eax ecx edx];\n"
        "int4 __cdecl sub_004000(int4 a);\n#pragma aux sub_004000 \"_*\" parm caller [eax] value [eax] modify exact [eax ecx edx];\n"
        "double sqrt(double); double sin(double);\nint __stdcall CloseHandle();\nint __stdcall sub_001000();\n";
    const std::string with = microsoft::header_for(header, {"CloseHandle"}, true);
    CB_CHECK(with.find("__segname") == std::string::npos);
    CB_CHECK(with.find("float __fastcall sub_003500(int4 self)") != std::string::npos);   // (its result is in ST0: no `value [eax]` is said)
    CB_CHECK(with.find("#define CODEBREAKER_IN_CODE\n") != std::string::npos);
    CB_CHECK(with.find("typedef unsigned __int64 uint8;") != std::string::npos);
    CB_CHECK(with.find("0xFFui64") != std::string::npos);
    CB_CHECK(with.find("double __cdecl sqrt(double); double __cdecl sin(double); ") != std::string::npos);
    CB_CHECK(with.find("CODEBREAKER_IMPORT int __stdcall CloseHandle();") != std::string::npos);
    CB_CHECK(with.find("\nint __stdcall sub_001000();") != std::string::npos);
    // (a method takes its object in ECX: a __fastcall, whose second argument is nobody's; an argument in EAX no word of theirs says)
    CB_CHECK(with.find("#pragma aux") == std::string::npos);
    CB_CHECK(with.find("int4 __fastcall sub_002000(int4 self,int codebreaker_edx,int4 a1);\n#define sub_002000(p0,p1) (sub_002000)(p0,0,p1)\n") != std::string::npos);
    CB_CHECK(with.find("int4 __fastcall sub_003000(int4 self);\n") != std::string::npos);
    CB_CHECK(with.find("extern struct codebreaker_unsaid sub_004000;\n") != std::string::npos);
    // (a declaration with a space before its bracket: CControlBar::CalcInsideRect of MFC30.DLL lost its object, and Paint did not start; a convention no
    // declaration is found for is said, not lost)
    const std::string spaced = microsoft::header_for("int4 sub_005000 (int4 self,int4 a1);\n#pragma aux sub_005000 \"_*\" parm routine [ecx] value [eax] modify [eax ecx edx];\nint4 (*table)(int4 a);\n"
                                                     "int4 sub_006000(int4 a);\nint4 sub_007000(int4 a);\n#pragma aux sub_006000 \"_*\" parm routine [ecx] value [eax] modify [eax ecx edx];\n", {}, true);
    CB_CHECK(spaced.find("int4 __fastcall sub_005000(int4 self,int codebreaker_edx,int4 a1);\n#define sub_005000(p0,p1) (sub_005000)(p0,0,p1)\n") != std::string::npos);
    CB_CHECK(spaced.find("int4 (*table)(int4 a);") != std::string::npos);
    CB_CHECK_EQ(microsoft::function_for("int4 \nsub_005000\n          (int4 self,\n          int4 a1)\n{\n  return a1;\n}\n",
                                        "int4 sub_005000 (int4 self,int4 a1);\n#pragma aux sub_005000 \"_*\" parm routine [ecx] value [eax] modify [eax ecx edx];\n"),
                std::string("int4 \n#undef sub_005000\n__fastcall sub_005000(int4 self,int codebreaker_edx,int4 a1)\n#define sub_005000(p0,p1) (sub_005000)(p0,0,p1)\n\n{\n  return a1;\n}\n"));
    CB_CHECK(spaced.find("extern struct codebreaker_unsaid sub_006000;\n") != std::string::npos);
    // (_setjmp is built into the compilers, which take one declaration of it: MSVCRT20.DLL of Windows 95 has its own)
    const std::string jumps = microsoft::header_for("int4 __cdecl _setjmp(int4 a);\n#pragma aux _setjmp \"_*\" parm caller [eax] value [eax] modify exact [eax ecx edx];\n", {}, true);
    CB_CHECK(jumps.find("extern struct codebreaker_unsaid _setjmp;") == std::string::npos);
    CB_CHECK(jumps.find("int __cdecl _setjmp();\nextern struct codebreaker_unsaid codebreaker_setjmp;\n#define _setjmp(p0) codebreaker_setjmp(p0)\n") != std::string::npos);
    CB_CHECK(microsoft::header_for("int __cdecl _setjmp();\n", {"_setjmp"}, true).find("CODEBREAKER_IMPORT int __cdecl _setjmp();") != std::string::npos);
    // (C 8.00 has no 64-bit integers: eight bytes that no arithmetic takes)
    // (what is for OpenWatcom alone is not for them: the ports, in SHELL32.DLL of Windows 95)
    const std::string ports = microsoft::header_for("#ifdef __WATCOMC__\nuint1 _inp(uint2 port);\n#pragma aux _inp = 0xEC parm [dx] value [al];\n#if 1\nint4 x;\n#else\nint4 y;\n#endif\n#else\n"
                                                    "int __cdecl _inp(unsigned short port);\n#if 1\n#pragma intrinsic(_inp)\n#endif\n#endif\nint4 after;\n", {}, true);
    CB_CHECK(ports.find("codebreaker_unsaid") == std::string::npos && ports.find("__WATCOMC__") == std::string::npos && ports.find("int4 x;") == std::string::npos && ports.find("int4 y;") == std::string::npos);
    CB_CHECK(ports.find("int __cdecl _inp(unsigned short port);\n#if 1\n#pragma intrinsic(_inp)\n#endif\nint4 after;\n") != std::string::npos);
    CB_CHECK(ports.find("#define halt_baddata() codebreaker_halt()\n") != std::string::npos);
    const std::string without = microsoft::header_for(header, {}, false);
    CB_CHECK(without.find("typedef struct codebreaker_eight uint8;") != std::string::npos);
    CB_CHECK(without.find("__int64") == std::string::npos);
});

CB_TEST("build.module_microsoft.a_module_s_name_may_have_a_dot", [] {
    using Import = std::pair<std::string, std::string>;
    CB_CHECK(microsoft::imported_from(" 'WINSPOOL.DRV'.'ClosePrinter'") == (Import{"WINSPOOL.DRV", "ClosePrinter"}));
    CB_CHECK(microsoft::imported_from(" 'KERNEL32'.'CloseHandle'") == (Import{"KERNEL32", "CloseHandle"}));
    CB_CHECK(microsoft::imported_from(" 'WINSPOOL.DRV'.203") == (Import{"WINSPOOL.DRV", "203"}));
    CB_CHECK(microsoft::imported_from(" KERNEL32.35") == (Import{"KERNEL32", "35"}));
});

CB_TEST("build.module_microsoft.every_number_of_a_function_is_exported", [] {
    std::map<std::string, std::string> linked_as;
    const std::vector<std::string> expected = {"    sub_0013D4 @1 NONAME", "    codebreaker_export_2=sub_0013D4 @2 NONAME", "    codebreaker_export_3=Beep @3 NONAME", "    Beep @4", "    ?ed$8=sub_002000 @5"};
    CB_CHECK(microsoft::export_lines({{1, "", "sub_0013D4"}, {2, "", "sub_0013D4"}, {3, "", "Beep"}, {4, "Beep", "Beep"}, {5, "?ed@8", "sub_002000"}}, linked_as) == expected);
    CB_CHECK(linked_as == (std::map<std::string, std::string>{{"?ed$8", "?ed@8"}}));
});

CB_TEST("build.module_microsoft.what_all_processes_share_is_a_section_of_its_own", [] {
    const std::string shared = "#pragma pack(push, 1)\nstruct layout_of_d {\n    int a;\n};\n#pragma pack(pop)\nstruct layout_of_d __based(__segname(\"CODEBREAKER_SHARED\")) d = {\n    { 1 },\n};\n\n";
    CB_CHECK_EQ(microsoft::shared_apart(shared),
                std::string("#pragma pack(push, 1)\nstruct layout_of_d {\n    int a;\n};\n#pragma pack(pop)\n#pragma data_seg(\"CBSHARED\")\nstruct layout_of_d d = {\n    { 1 },\n};\n#pragma data_seg()\n\n"));
    CB_CHECK_EQ(microsoft::shared_apart("struct layout_of_e e = {\n    { 1 },\n};\n"), std::string("struct layout_of_e e = {\n    { 1 },\n};\n"));
});

CB_TEST("build.module_microsoft.an_import_table_as_an_object", [] {
    const std::vector<microsoft::ImportedModule> modules = {
        {"KERNEL32.dll", {{"CloseHandle", 12, {"_CloseHandle@4"}}, {"Sleep", 3, {}}}},
        {"COMCTL32.dll", {{"", 6, {"_COMCTL32_ord_6@8", "_COMCTL32_ord_6@12"}}}},
    };
    const cb::Bytes data = microsoft::import_object(modules, {"_CloseHandle@4"});
    const coff::Object o = coff::Object::parse(data);
    CB_CHECK_EQ(o.machine(), coff::kI386);
    const auto symbol = [&](std::string_view name) -> std::optional<coff::Symbol> {
        for (const auto& y : o.symbols())
            if (y && y->name == name) return y;
        return std::nullopt;
    };
    CB_CHECK(symbol("__imp__CloseHandle@4") && symbol("_CloseHandle@4") && symbol("__imp__COMCTL32_ord_6@8") && symbol("__imp__COMCTL32_ord_6@12"));
    CB_CHECK(!symbol("_COMCTL32_ord_6@8"));
    // the slots: two names, an end, a number, an end; both symbols of the import by number are its slot
    CB_CHECK_EQ(symbol("__imp__CloseHandle@4")->value, 0U);
    CB_CHECK_EQ(symbol("__imp__COMCTL32_ord_6@8")->value, 12U);
    CB_CHECK_EQ(symbol("__imp__COMCTL32_ord_6@12")->value, 12U);
    for (const coff::Section& s : o.sections()) {
        const cb::ByteView raw = o.raw_data(s);
        if (s.name == ".idata$2") CB_CHECK_EQ(raw.size(), 40U);
        if (s.name == ".idata$3") CB_CHECK_EQ(raw.size(), 20U);
        if (s.name == ".idata$5") {
            CB_CHECK_EQ(raw.size(), 20U);
            CB_CHECK(raw[12] == 6 && raw[15] == 0x80);
        }
        if (s.name == ".text") CB_CHECK(raw.size() == 6 && raw[0] == 0xFF && raw[1] == 0x25 && o.relocations(s).size() == 1);
    }
});

// Microsoft's old linkers break at some 355 objects.
CB_TEST("build.module_microsoft.two_objects_as_one", [] {
    const cb::Bytes first = microsoft::import_object({{"KERNEL32.dll", {{"CloseHandle", 12, {"_CloseHandle@4"}}}}}, {"_CloseHandle@4"});
    const cb::Bytes second = microsoft::import_object({{"USER32.dll", {{"GetClientRect", 7, {"_GetClientRect@8"}}}}}, {"_GetClientRect@8"});
    const cb::Bytes both = microsoft::join_objects({first, second});
    const coff::Object o = coff::Object::parse(both), a = coff::Object::parse(first), b = coff::Object::parse(second);
    CB_CHECK_EQ(o.sections().size(), a.sections().size() + b.sections().size());
    CB_CHECK_EQ(o.symbols().size(), a.symbols().size() + b.symbols().size());
    if (o.sections().size() != a.sections().size() + b.sections().size() || o.symbols().size() != a.symbols().size() + b.symbols().size()) return;
    for (std::size_t n = 0; n < o.sections().size(); ++n) {
        const bool later = n >= a.sections().size();
        const coff::Object& from = later ? b : a;
        const coff::Section& was = from.sections()[later ? n - a.sections().size() : n];
        CB_CHECK(std::ranges::equal(o.raw_data(o.sections()[n]), from.raw_data(was)));
        const auto now = o.relocations(o.sections()[n]), before = from.relocations(was);
        CB_CHECK_EQ(now.size(), before.size());
        for (std::size_t k = 0; k < std::min(now.size(), before.size()); ++k) {
            const auto& there = o.symbols()[now[k].symbol];
            const auto& here = from.symbols()[before[k].symbol];
            CB_CHECK(there && here && there->name == here->name && there->value == here->value && now[k].offset == before[k].offset && now[k].type == before[k].type);
            if (there && here && here->sec > 0) CB_CHECK_EQ(there->sec, here->sec + (later ? static_cast<int>(a.sections().size()) : 0));
        }
    }
});

CB_TEST("build.module_microsoft.a_function_the_library_has_too_gets_another_name", [] {
    const std::string said = "LIBC.LIB(exsup.obj) : error LNK2005: __local_unwind2 already defined in k0028.obj\nk0002.obj : error LNK2005: _mine already defined in k0001.obj\n"
                             "LIBC.LIB(a.obj) : error LNK2005: \"_free\" already defined in k0001.obj\nwininet.dll : error LNK1169: one or more multiply defined symbols found\n";
    CB_CHECK(microsoft::also_in_library(said) == (std::set<std::string>{"__local_unwind2", "_free"}));
    const cb::Bytes object = microsoft::import_object({{"KERNEL32.dll", {{"CloseHandle", 12, {"_CloseHandle@4"}}, {"Beep", 13, {"_Beep@8"}}}}}, {"_CloseHandle@4", "_Beep@8"});
    const auto names = [](const cb::Bytes& b) {
        std::vector<std::string> out;
        const coff::Object o = coff::Object::parse(b);
        for (const auto& s : o.symbols())
            if (s) out.push_back(s->name);
        return out;
    };
    std::vector<std::string> expected = names(object);
    std::ranges::replace(expected, std::string("_CloseHandle@4"), std::string("_CloseHandle@$"));
    std::ranges::replace(expected, std::string("_Beep@8"), std::string("_Beep@$"));
    const cb::Bytes now = microsoft::with_symbol_renamed(microsoft::with_symbol_renamed(object, "_CloseHandle@4", "_CloseHandle@$"), "_Beep@8", "_Beep@$");
    CB_CHECK(names(now) == expected && expected != names(object));
    CB_CHECK(microsoft::with_symbol_renamed(object, "_CloseHandle@", "_CloseHandle$") == object);   // (the whole name only)
});

CB_TEST("build.module_microsoft.a_function_that_runs_on_stays_with_the_next", [] {
    const std::string source =
        "segment _TEXT\nglobal _a\nL1000:\n    mov cl, 0xa\n    int3\n    db 0xcc,0xcc\nglobal _b\nL1010:\n    ret 0x4\n    db 0xcc\n"
        "global _c\nL1020:\n    jmp near L1000\nglobal _d\nL1030:\n    db 0EBh,00Ah\nglobal _e\nL1040:\n    ret\nglobal _f\nL1050:\n    dd L1040\n"
        "global _g\nL1060:\n    ret\nD5000 equ $+0x8e4\nglobal _h\nL1070:\n    ret\n";
    const std::vector<std::vector<std::string>> pieces = {{"_a", "_b"}, {"_c"}, {"_d", "_e"}, {"_f"}, {"_g"}, {"_h"}};
    CB_CHECK(microsoft::assembly_pieces(source) == pieces);

    // jecxz reaches no other file: _k is one with the piece that has the label, and what stands between (USER32's EnumChildWindows)
    const std::string near_ones =
        "segment _TEXT\nglobal _i\nL1000:\n    ret\nglobal _k\nL1010:\n    jecxz L1030\n    jmp near L1000\nglobal _l\nL1020:\n    ret\nglobal _m\nL1030:\n    ret\nglobal _n\nL1040:\n    ret\n";
    const std::vector<std::vector<std::string>> together = {{"_i"}, {"_k", "_l", "_m"}, {"_n"}};
    CB_CHECK(microsoft::assembly_pieces(near_ones) == together);
    // so does a short jump written as its bytes; a `group` is no line of a piece
    CB_CHECK(microsoft::assembly_pieces(cb::text::replace_all(near_ones, "jecxz L1030", "db 0x74\n    db L1030-($+1)\ngroup _INIT _INIT_TEXT")) == together);

    // numbers in front of the first function are a piece of their own, a named place further on is none
    const std::string numbers =
        "segment _TEXT\nglobal _codebreaker_at_1000\n_codebreaker_at_1000:\nL1000:\n    db 1,2\n    ret\nglobal _o\nL1010:\n    nop\nglobal _codebreaker_at_1011\n_codebreaker_at_1011:\nL1011:\n    ret\n";
    const std::vector<std::vector<std::string>> first = {{"_codebreaker_at_1000"}, {"_o"}};
    CB_CHECK(microsoft::assembly_pieces(numbers) == first);
});

CB_TEST("build.module_microsoft.exports_by_their_own_names", [] {
    // A file with one section, an export table: Alpha, Zed$8 (which is ?ed@8, so it comes first), functions 0 and 1.
    cb::Bytes file(0x400, 0);
    const auto put = [&](std::size_t at, std::uint32_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) file[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
    };
    const auto text = [&](std::size_t at, std::string_view s) { std::ranges::copy(s, file.begin() + static_cast<std::ptrdiff_t>(at)); };
    text(0, "MZ"), put(0x3c, 0x40, 4), text(0x40, "PE");
    put(0x44, 0x14c, 2), put(0x46, 1, 2), put(0x54, 224, 2), put(0x56, 0x2102, 2);
    const std::size_t optional = 0x58;
    put(optional, 0x10b, 2), put(optional + 28, 0x10000000, 4), put(optional + 32, 0x1000, 4), put(optional + 36, 0x200, 4);
    put(optional + 56, 0x2000, 4), put(optional + 60, 0x200, 4), put(optional + 92, 16, 4), put(optional + 96, 0x1000, 4), put(optional + 100, 0x100, 4);
    const std::size_t section = optional + 224;
    text(section, ".edata"), put(section + 8, 0x200, 4), put(section + 12, 0x1000, 4), put(section + 16, 0x200, 4), put(section + 20, 0x200, 4);
    const std::size_t table = 0x200;
    put(table + 12, 0x1080, 4), put(table + 16, 1, 4), put(table + 20, 2, 4), put(table + 24, 2, 4);
    put(table + 28, 0x1040, 4), put(table + 32, 0x1050, 4), put(table + 36, 0x1060, 4);
    put(table + 0x40, 0x1100, 4), put(table + 0x44, 0x1110, 4), put(table + 0x50, 0x1090, 4), put(table + 0x54, 0x10a0, 4), put(table + 0x62, 1, 2);
    text(table + 0x80, "m.dll"), text(table + 0x90, "Alpha"), text(table + 0xa0, "Zed$8");

    microsoft::rename_exports(file, {{"Zed$8", "?ed@8"}});
    const auto name_at = [&](std::size_t n) { return std::string(reinterpret_cast<const char*>(file.data()) + 0x200 + file[table + 0x50 + 4 * n]); };
    CB_CHECK_EQ(name_at(0), std::string("?ed@8"));
    CB_CHECK_EQ(name_at(1), std::string("Alpha"));
    CB_CHECK_EQ(int(file[table + 0x60]), 1);
    CB_CHECK_EQ(int(file[table + 0x62]), 0);
});

CB_TEST("build.module_microsoft.resources_as_a_file", [] {
    const cb::Bytes data = microsoft::resource_file({{16U, 1U, 0x409U, 0, {1, 2, 3}}, {std::string("KIND"), 7U, 0U, 0, {4}}});
    const std::vector<cb::formats::resources::Resource> back = cb::build::resources::read_res(data, true);
    CB_CHECK_EQ(back.size(), 2U);
    CB_CHECK(back[0].type == cb::formats::resources::Ident(16U) && back[0].language == 0x409U && back[0].data == cb::Bytes({1, 2, 3}));
    CB_CHECK(back[1].type == cb::formats::resources::Ident(std::string("KIND")) && back[1].name == cb::formats::resources::Ident(7U) && back[1].data == cb::Bytes({4}));
});

CB_TEST("build.module_microsoft.the_tools_by_the_version_of_the_linker", [] {
    const cb::fs::ScopedTempDir temp("microsoft");
    const std::filesystem::path compilers = temp.path() / "compilers";
    for (const char* v : {"msvc-1.10-nt", "msvc-2.0", "msvc-2.1", "msvc-4.0"})
        for (const char* tool : {"CL.EXE", "LINK.EXE", "RC.EXE"}) cb::fs::write_text(compilers / v / "BIN" / tool, "x");
    CB_CHECK_THROWS_AS(cb::UsageError, microsoft::tools_for(2, 50, compilers));   // (no assembler)
    cb::fs::write_text(temp.path() / "assemblers" / "masm-6.13" / "ML.EXE", "x");
    CB_CHECK_EQ(microsoft::tools_for(2, 23, compilers).name, std::string("Visual C++ 1.10 for Windows NT"));
    CB_CHECK(!microsoft::tools_for(2, 23, compilers).has_int64);
    CB_CHECK_EQ(microsoft::tools_for(2, 50, compilers).name, std::string("Visual C++ 2.0"));
    CB_CHECK_EQ(microsoft::tools_for(2, 55, compilers).name, std::string("Visual C++ 2.1"));
    CB_CHECK_EQ(microsoft::tools_for(2, 60, compilers).name, std::string("Visual C++ 2.0"));
    CB_CHECK_EQ(microsoft::tools_for(3, 10, compilers).name, std::string("Visual C++ 4.0"));
    CB_CHECK(!microsoft::tools_for(3, 10, compilers).note.empty());
});
