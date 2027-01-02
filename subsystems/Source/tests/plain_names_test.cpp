// Tests of the C a person reads (source/plain_names): a small program made here, first with nothing that names its parts, then with a symbol file's names.
#include "source/plain_names.hpp"

#include <cstring>

#include "core/testing.hpp"
#include "core/text.hpp"

using namespace cb;
namespace pn = cb::source::plain_names;
namespace proto = cb::symbols::prototypes;

namespace {

constexpr std::uint32_t kData = 0x402000;

void put16(Bytes& b, std::size_t at, std::uint32_t v) { b[at] = static_cast<std::uint8_t>(v); b[at + 1] = static_cast<std::uint8_t>(v >> 8); }
void put32(Bytes& b, std::size_t at, std::uint32_t v) { put16(b, at, v); put16(b, at + 2, v >> 16); }
void put_text(Bytes& b, std::size_t at, std::string_view s) { std::memcpy(b.data() + at, s.data(), s.size()); }

// A program at 0x400000 that cannot be moved: .text at 0x401000 (empty), .data at 0x402000 (0x200 bytes held, 0x300 in memory).
//   +00 "Cannot open file %s\n"   +20 "size %d of %d\n"   +40 a table of two functions   +50 five numbers   +70 a counter   +200 zeros
Bytes program_file() {
    Bytes b(0x600, 0);
    put_text(b, 0, "MZ");
    put32(b, 0x3c, 0x80);
    put_text(b, 0x80, "PE");
    put16(b, 0x84, 0x14c);
    put16(b, 0x86, 2);
    put16(b, 0x94, 0xe0);
    put16(b, 0x96, 0x102);
    put16(b, 0x98, 0x10b);
    put32(b, 0x98 + 28, 0x400000);
    put32(b, 0x98 + 32, 0x1000);
    put32(b, 0x98 + 36, 0x200);
    put32(b, 0x98 + 56, 0x3000);
    put32(b, 0x98 + 60, 0x200);
    put32(b, 0x98 + 92, 16);
    const auto section = [&](std::size_t at, std::string_view name, std::uint32_t size, std::uint32_t rva, std::uint32_t raw, std::uint32_t kind) {
        put_text(b, at, name);
        put32(b, at + 8, size);
        put32(b, at + 12, rva);
        put32(b, at + 16, 0x200);
        put32(b, at + 20, raw);
        put32(b, at + 36, kind);
    };
    section(0x178, ".text", 0x200, 0x1000, 0x200, 0x60000020);
    section(0x1a0, ".data", 0x300, 0x2000, 0x400, 0xc0000040);
    put_text(b, 0x400, "Cannot open file %s\n");
    put_text(b, 0x420, "size %d of %d\n");
    put32(b, 0x440, 0x401000);
    put32(b, 0x444, 0x401100);
    for (std::uint32_t i = 0; i < 5; ++i) put32(b, 0x450 + 4 * i, i * 0x11);
    put32(b, 0x470, 3);
    return b;
}

struct Fixture {
    Fixture() : image(formats::pe::Image::parse(program_file())), table(headers()), sdk({}, table, symbols::sdk_structs::StructTable({})) {
        evidence.sdk = &sdk;
        evidence.image = &image;
        evidence.string_at = [this](std::uint32_t at) -> std::optional<pn::Text> {
            if (at < kData || at >= kData + 0x40) return std::nullopt;
            const auto held = image.read_rva(at - 0x400000, 0x20);
            std::string text(reinterpret_cast<const char*>(held->data()));
            return text.size() < 2 ? std::nullopt : std::optional<pn::Text>(pn::Text{text, false});
        };
        add(0x401000, "sub_001000", "int4 sub_001000(int4 a1)\n\n{\n  sub_001080(0x402020,1,2);\n  iRam00402070 = iRam00402070 + 1;\n  return 0;\n}");
        add(0x401040, "WinMain", "int4 WinMain(int4 a1)\n\n{\n  int4 iVar1;\n  iVar1 = CreateFileA(a1,0,0);\n  sub_001080(0x402000,a1);\n  sub_0010C0(iVar1);\n"
                                 "  sub_001080(0x402020,3,4);\n  return *(int4 *)(iVar1 * 4 + 0x402050) + iRam00402200;\n}");
        add(0x401080, "sub_001080", "int4 sub_001080(int4 a1)\n\n{\n  return a1 + iRam00402070;\n}");
        add(0x4010c0, "sub_0010C0", "int4 sub_0010C0(int4 a1)\n\n{\n  s_sub_0010C0_a1 *p;\n  ShowWindow(a1,5);\n  return *(int4 *)(a1 * 4 + 0x402040);\n}");
        add(0x401100, "sub_001100", "int4 sub_001100(void)\n\n{\n  return 0;\n}");
        program.header = "typedef int int4; typedef unsigned int uint4;\ntypedef struct s_sub_0010C0_a1 s_sub_0010C0_a1;\nint __stdcall CreateFileA();\nint4 sub_001000();\n"
                         "#define iRam00402070 (*(int4 *)0x00402070)\n#define iRam00402200 (*(int4 *)0x00402200)\n";
    }
    static proto::Headers headers() {
        proto::Headers h;
        h.w32.insert_or_assign("CreateFileA", proto::Prototype{"HANDLE", "stdcall", "WINAPI", {{"LPCSTR", "lpFileName"}, {"DWORD", "dwAccess"}, {"DWORD", "dwShare"}}, "winbase.h"});
        h.w32.insert_or_assign("ShowWindow", proto::Prototype{"BOOL", "stdcall", "WINAPI", {{"HWND", "hWnd"}, {"int", "nCmdShow"}}, "winuser.h"});
        return h;
    }
    void add(std::uint32_t at, const std::string& name, const std::string& text) {
        program.texts.insert_or_assign(name, text);
        program.order.push_back(name);
        program.places.insert_or_assign(at, name);
    }
    std::string all() const {
        std::string out;
        for (const auto& [name, text] : program.texts) out += text + "\n";
        return out;
    }
    bool says(std::string_view what) const { return all().find(what) != std::string::npos; }

    formats::pe::Image image;
    proto::PrototypeTable table;
    source::readable::Sdk sdk;
    pn::Evidence evidence;
    pn::Program program;
};

bool has(const std::string& text, std::string_view what) { return text.find(what) != std::string::npos; }

}  // namespace

CB_TEST("source.plain_names.words_of_a_message", [] {
    CB_CHECK_EQ(pn::words_as_name("Cannot open file %s\n"), "CannotOpenFile");
    CB_CHECK_EQ(pn::words_as_name("%08lx: %s"), "");
    CB_CHECK(pn::is_placeholder("sub_0019CB"));
    CB_CHECK(!pn::is_placeholder("sub_window"));
});

CB_TEST("source.plain_names.a_program_nothing_names_has_no_name_made_of_an_address", [] {
    Fixture f;
    const pn::Made made = pn::write(f.program, f.evidence);
    CB_CHECK_EQ(made.functions, std::size_t{4});
    CB_CHECK(!f.says("sub_0010"));
    CB_CHECK(!f.says("Ram0040"));
    CB_CHECK(!has(f.program.header, "sub_0010"));                         // (the structure named after a function too)
    CB_CHECK(f.says("print_format((int4)\"size %d of %d\\n\",1,2)"));      // the program's own printf, by how it is called
    CB_CHECK(f.says("do_ShowWindow("));
    CB_CHECK(f.says("s_do_ShowWindow_a1 *p;"));
    CB_CHECK(f.says("return_0(void)"));
    CB_CHECK(f.says("/* a name made up from the code: calls ShowWindow. At 0x4010c0. */"));
    CB_CHECK_EQ(f.program.places.at(0x4010c0), "do_ShowWindow");
    CB_CHECK(f.program.texts.find("do_ShowWindow") != nullptr);
});

// (LZ32's `do_SMapLS_IP_EBP_8_SUnMapLS_IP_EBP_8`: its caller says more)
CB_TEST("source.plain_names.imports_that_say_nothing_name_no_function", [] {
    Fixture f;
    f.add(0x401140, "sub_001140", "int4 sub_001140(int4 a1)\n\n{\n  SMapLS_IP_EBP_8();\n  SUnMapLS_IP_EBP_8();\n  return iRam00402070;\n}");
    f.add(0x401180, "CopyIt", "int4 CopyIt(int4 a1)\n\n{\n  return sub_001140(a1) + 1;\n}");
    pn::write(f.program, f.evidence);
    CB_CHECK_EQ(f.program.places.at(0x401140), "CopyIt_part1");
});

CB_TEST("source.plain_names.the_types_windows_gives", [] {
    Fixture f;
    pn::write(f.program, f.evidence);
    CB_CHECK(f.says("do_ShowWindow(HWND hWnd)"));
    CB_CHECK(f.says("WinMain(LPCSTR lpFileName)"));
    CB_CHECK(has(f.program.header, "typedef int4 HWND;"));
});

CB_TEST("source.plain_names.the_data_is_defined_with_what_it_holds", [] {
    Fixture f;
    const std::string data = pn::write(f.program, f.evidence).data_file;
    CB_CHECK(has(data, "= {\n    (int4)callback1, (int4)return_0\n};"));   // a table of functions
    CB_CHECK(has(data, "WinMain_data[8] = {\n    0, 0x11, 0x22, 0x33, 0x44\n};"));
    CB_CHECK(has(data, "{\n    3\n};"));                                    // the counter, and the zeros after it
    CB_CHECK(!has(data, "Cannot open"));                                      // a text only passed on is written where it is
    CB_CHECK(has(f.program.header, "extern "));
});

CB_TEST("source.plain_names.a_symbol_file_names_the_data", [] {
    Fixture f;
    f.evidence.symbols = {{0x402000, "_szCannot"}, {0x402020, "_szSize"}, {0x402040, "_Table"}, {0x402050, "_Numbers"}, {0x402070, "_WinMain"}, {0x402200, "_cUsers"}};
    const std::string data = pn::write(f.program, f.evidence).data_file;
    CB_CHECK(has(data, "char szSize[32] = \"size %d of %d\\n\";"));
    CB_CHECK(has(data, "Table[4] = {"));
    CB_CHECK(has(data, "Numbers[8] = {"));
    CB_CHECK(f.says("(int4)szSize"));
    CB_CHECK(f.says("(int4)Numbers)"));
    CB_CHECK(f.says("g_WinMain"));      // (a function has the name already)
    CB_CHECK(f.says("cUsers"));
});

CB_TEST("source.plain_names.an_address_that_spells_a_text_is_an_address", [] {
    Fixture f;
    Bytes file = program_file();
    put32(file, 0x440, 0x402020);   // ("  @")
    put32(file, 0x444, 0);
    put32(file, 0x448, 0x402020);
    put32(file, 0x98 + 96 + 5 * 8, 0x1180);   // (the list of addresses, which says that both are)
    put32(file, 0x98 + 96 + 5 * 8 + 4, 12);
    put32(file, 0x380, 0x2000);
    put32(file, 0x384, 12);
    put16(file, 0x388, 0x3040);
    put16(file, 0x38a, 0x3048);
    f.image = formats::pe::Image::parse(file);
    f.evidence.string_at = [&f](std::uint32_t at) -> std::optional<pn::Text> {
        const auto held = f.image.read_rva(at - 0x400000, 0x20);
        const std::string text(held ? reinterpret_cast<const char*>(held->data()) : "");
        return text.size() < 2 ? std::nullopt : std::optional<pn::Text>(pn::Text{text, false});
    };
    f.evidence.symbols = {{0x402000, "_szCannot"}, {0x402020, "_szSize"}, {0x402040, "_Table"}, {0x402050, "_Numbers"}};
    CB_CHECK(has(pn::write(f.program, f.evidence).data_file, "Table[4] = {\n    (int4)szSize, 0, (int4)szSize\n};"));
});

// Windows NT 4's EVENTLOG: the interface for remote calls is no whole number of addresses long, and two bytes in it look like a text of two characters.
CB_TEST("source.plain_names.a_table_of_an_uneven_length_keeps_its_addresses", [] {
    Fixture f;
    Bytes file = program_file();
    put32(file, 0x480, 0x402020);
    put16(file, 0x48a, 0x4030);   // ("0@")
    put32(file, 0x4a0, 0x40208a);
    put16(file, 0x4aa, 0x7766);   // (the next one's)
    put32(file, 0x484, 0x401190);
    put_text(file, 0x390, "AE");   // (a name of two letters among the code: T1INSTAL's)
    put32(file, 0x98 + 96 + 5 * 8, 0x1180);
    put32(file, 0x98 + 96 + 5 * 8 + 4, 16);
    put32(file, 0x380, 0x2000);
    put32(file, 0x384, 16);
    put16(file, 0x388, 0x3080);
    put16(file, 0x38a, 0x30a0);
    put16(file, 0x38c, 0x3084);
    f.image = formats::pe::Image::parse(file);
    f.evidence.string_at = [&f](std::uint32_t at) -> std::optional<pn::Text> {
        const auto held = f.image.read_rva(at - 0x400000, 0x20);
        const std::string text(held ? reinterpret_cast<const char*>(held->data()) : "");
        return text.size() < 2 || at < 0x402000 ? std::nullopt : std::optional<pn::Text>(pn::Text{text, false});   // (too short to be found among the code)
    };
    f.evidence.is_code = [](std::uint32_t at) { return at < 0x401180 || at >= 0x401190; };   // (the name is thought to be a function: a table points at it)
    f.evidence.symbols = {{0x402000, "_szCannot"}, {0x402020, "_szSize"}, {0x402040, "_Table"}, {0x402050, "_Numbers"}, {0x402080, "_Interface"}, {0x4020aa, "_Next"}};
    const pn::Program before = f.program;   // (writing it changes it)
    const std::string data = pn::write(f.program, f.evidence).data_file;
    const std::size_t at = data.find("int4 Interface[11] = {");
    CB_CHECK(at != std::string::npos);
    const std::string table = at == std::string::npos ? data : data.substr(at, data.find("};", at) - at);
    CB_CHECK(has(table, "(int4)szSize, (int4)\"AE\", 0x40300000,"));
    CB_CHECK(has(table, "((int4)((char *)Interface + 0xa)), 0, 0x77660000"));
    put32(file, 0x390, 0);   // (an empty name, and the next one behind it)
    put_text(file, 0x394, "SY");
    f.image = formats::pe::Image::parse(file);
    f.program = before;
    CB_CHECK(has(pn::write(f.program, f.evidence).data_file, "(int4)szSize, (int4)\"\", 0x40300000,"));
    put32(file, 0x394, 0);   // (zeros and nothing behind them: no text)
    f.image = formats::pe::Image::parse(file);
    f.program = before;
    CB_CHECK(!has(pn::write(f.program, f.evidence).data_file, "(int4)\"\""));
});

CB_TEST("source.plain_names.a_table_whose_first_index_is_a_character", [] {
    Fixture f;
    f.evidence.symbols = {{0x402000, "_szCannot"}, {0x402020, "_szSize"}, {0x402030, "_Before"}, {0x402050, "_Lookup"}, {0x402070, "_cDone"}};
    f.add(0x401140, "Out", "int4 Out(uint1 c)\n\n{\n  if (((char)c < ' ') || ('x' < (char)c)) {\n    return 0;\n  }\n  return *(uint1 *)((char)c + 0x402030) & 0xf;\n}");
    f.add(0x4011c0, "Other", "int4 Other(uint1 c)\n\n{\n  return *(uint1 *)((char)c + 0x402030) & 0xf;\n}");
    pn::write(f.program, f.evidence);
    CB_CHECK(f.says("(char)c + ((int4)((char *)Lookup - 0x20))"));
    CB_CHECK(f.says("(char)c + (int4)Before"));
});

// The runtime library's messages lie eight bytes behind the name before them: the loop over them ends where that one ends, not where the next name begins.
CB_TEST("source.plain_names.a_loop_ends_at_the_end_of_its_own_table", [] {
    Fixture f;
    f.evidence.symbols = {{0x402000, "_szCannot"}, {0x402020, "_szSize"}, {0x402050, "_Before"}, {0x402070, "_Next"}, {0x402080, "_cDone"}};
    f.add(0x401140, "Look", "int4 Look(int4 a1)\n\n{\n  int4 *p;\n  p = (int4 *)0x402058;\n  do {\n    if (*p == a1) break;\n    p = p + 2;\n  } while (p < (int4 *)0x402070);\n  return *p;\n}");
    pn::write(f.program, f.evidence);
    CB_CHECK(f.says("while (p < (int4 *)((int4)((char *)Before + 0x20)))"));
    Fixture g;   // (from the fifth number on, and past the end by less than that)
    g.evidence.symbols = {{0x402000, "_szCannot"}, {0x402020, "_szSize"}, {0x402050, "_Before"}, {0x402070, "_Next"}, {0x402090, "_cDone"}};
    g.add(0x401140, "Look", "int4 Look(int4 a1)\n\n{\n  int4 *p;\n  p = (int4 *)0x402060;\n  do {\n    p = p + 5;\n  } while (p < (int4 *)0x40207c);\n  return p < (int4 *)0x402084;\n}");
    pn::write(g.program, g.evidence);
    CB_CHECK(g.says("while (p < (int4 *)((int4)((char *)Before + 0x2c)))"));
    CB_CHECK(!g.says("Before + 0x34"));
});
// The same where the decompiler wrote the name of the variable behind the table: built again, that one is somewhere else. What the variable holds is no end.
CB_TEST("source.plain_names.a_loop_does_not_end_at_the_next_variables_name", [] {
    Fixture f;
    f.evidence.symbols = {{0x402000, "_szCannot"}, {0x402020, "_szSize"}, {0x402050, "_Before"}, {0x402070, "_Next"}, {0x402080, "_cDone"}};
    f.add(0x401140, "Look", "int4 Look(int4 a1)\n\n{\n  int4 *p;\n  p = (int4 *)0x402050;\n  do {\n    *p = a1;\n    p = p + 1;\n  } while (p < &iRam00402070);\n  return (int4)p < iRam00402070;\n}");
    pn::write(f.program, f.evidence);
    CB_CHECK(f.says("while (p < (int4 *)((int4)((char *)Before + 0x20)))"));
    CB_CHECK(f.says("return (int4)p < Next"));
});

// A table of texts, each in a place of the same size: only the first has the name, and a walk up to the next name says that all of it is the table.
CB_TEST("source.plain_names.a_table_of_texts_is_one", [] {
    Fixture f;
    f.evidence.symbols = {{0x402000, "_szNames"}, {0x402050, "_Before"}, {0x402070, "_Next"}};
    f.add(0x401140, "Look", "int4 Look(int4 a1)\n\n{\n  uint4 p;\n  p = 0x402000;\n  do {\n    sub_001080(p,a1);\n    p = p + 0x20;\n  } while (p < 0x402050);\n  return 0;\n}");
    pn::write(f.program, f.evidence);
    CB_CHECK(f.says("while (p < ((int4)((char *)szNames + 0x50)))"));
});

// A table of structures, each a number and a text: the index says how long one is, and the table goes on to the next name. VSMSW of Windows NT 4.
CB_TEST("source.plain_names.a_table_of_numbers_and_texts_is_one", [] {
    for (const char* place : {"i * 0x28 + 0x402000", "0x402000 + i * 0x28"}) {
        Fixture f;
        f.evidence.symbols = {{0x402000, "_Types"}, {0x402050, "_Before"}, {0x402070, "_Next"}};
        f.add(0x401140, "Look", std::string("int4 Look(int4 i)\n\n{\n  return *(int2 *)(") + place + ");\n}");
        CB_CHECK(has(pn::write(f.program, f.evidence).data_file, "Types[20]"));
    }
});

// The text in each entry of such a table, reached by the address of the first one: it is the table's, not a text of its own. VSWORD of Windows NT 4.
CB_TEST("source.plain_names.a_text_an_index_is_added_to_is_a_tables", [] {
    Fixture f;
    f.evidence.symbols = {{0x402000, "_Types"}, {0x402050, "_Before"}, {0x402070, "_Next"}};
    f.add(0x401140, "Look", "int4 Look(int4 i)\n\n{\n  return lstrlenA(i * 0x28 + 0x402020);\n}");
    f.add(0x401160, "Letter", "int4 Letter(int4 i)\n\n{\n  return *(char *)(i + 0x402000);\n}");
    pn::write(f.program, f.evidence);
    CB_CHECK_EQ(f.says("(char *)Types + 0x20") ? std::string() : f.all(), std::string());
});

// ADVAPI32's key schedule is filled from index 1: `preS + 2fh + j` is the table behind preS, counted from one.
CB_TEST("source.plain_names.a_table_counted_from_one_is_itself", [] {
    Fixture f;
    f.evidence.symbols = {{0x402000, "_szCannot"}, {0x402020, "_szSize"}, {0x402050, "_Before"}, {0x402070, "_Next"}, {0x402080, "_cDone"}};
    f.add(0x401140, "Fill", "int4 Fill(int4 a1)\n\n{\n  int4 j;\n  j = 0;\n  do {\n    j = j + 1;\n    *(uint1 *)(a1 + 0x40206f + j) = 1;\n  } while (j < 8);\n  return j;\n}");
    pn::write(f.program, f.evidence);
    CB_CHECK(f.says("Next - 0x1"));
    CB_CHECK(!f.says("Before + 0x1f"));
    Fixture g;   // (the one before is the function's as well: its last byte)
    g.evidence.symbols = f.evidence.symbols;
    g.add(0x401140, "Fill", "int4 Fill(int4 a1)\n\n{\n  *(uint1 *)(a1 + 0x402050) = 2;\n  *(uint1 *)(a1 + 0x40206f) = 1;\n  return 0;\n}");
    pn::write(g.program, g.evidence);
    CB_CHECK(g.says("Before + 0x1f"));
});

// SHELL32's c_SpecialDirInfo lies right before a function: the loop over it was written to end at that one's name.
CB_TEST("source.plain_names.a_loop_does_not_end_at_a_functions_name", [] {
    Fixture f;
    Bytes file = program_file();
    for (std::uint32_t i = 0; i < 4; ++i) put32(file, 0x380 + 4 * i, 0x30 + i);
    f.image = formats::pe::Image::parse(file);
    f.evidence.is_code = [](std::uint32_t at) { return at < 0x401180 || at >= 0x401190; };
    f.evidence.symbols = {{0x401180, "_c_Info"}, {0x402040, "_Table"}, {0x402050, "_Numbers"}};
    f.add(0x401190, "Check", "int4 Check(void)\n\n{\n  return 1;\n}");
    f.add(0x401140, "Look", "int4 Look(int4 a1)\n\n{\n  code *p;\n  p = (code *)0x401180;\n  do {\n    if (*(int4 *)p == a1) break;\n    p = (char *)p + 8;\n  } while ((uint4)p < (uint4)Check);\n  return Check();\n}");
    pn::write(f.program, f.evidence);
    CB_CHECK(f.says("while ((uint4)p < (uint4)((int4)((char *)c_Info + 0x10)))"));
    CB_CHECK(f.says("return Check();"));
});

// A function of Windows that is handed on is its name, not what is at a number.
CB_TEST("source.plain_names.a_function_of_windows_handed_on", [] {
    Fixture f;
    Bytes file = program_file();
    put32(file, 0x98 + 96 + 8, 0x2100);
    put32(file, 0x98 + 96 + 12, 40);
    put32(file, 0x500, 0x2140);
    put32(file, 0x50c, 0x2160);
    put32(file, 0x510, 0x2150);
    put32(file, 0x540, 0x2170);
    put32(file, 0x550, 0x2170);
    put_text(file, 0x560, "KERNEL32.dll");
    put_text(file, 0x572, "CreateFileA");
    f.image = formats::pe::Image::parse(file);
    f.program.header += "#define iRam00402150 (*(int4 *)0x00402150)\n";
    f.add(0x401140, "Give", "int4 Give(void)\n\n{\n  return sub_001080(iRam00402150);\n}");
    pn::write(f.program, f.evidence);
    CB_CHECK(has(f.program.header, "#define iRam00402150 ((int4)CreateFileA)\n"));
    CB_CHECK(has(f.program.header, "int __stdcall CreateFileA(int4"));
    CB_CHECK(!has(f.program.header, "0x00402150"));
});

// SHELL32's `c_mem`: one address among the code, and right behind it code nothing is seen to run, with addresses of its own.
CB_TEST("source.plain_names.a_table_among_the_code_ends_before_code", [] {
    Fixture f;
    Bytes file = program_file();
    put32(file, 0x98 + 28, 0x10000000);
    const std::uint32_t held[] = {0x10001000, 0x00a1c033, 0x90100010, 0xcccccccc, 0xcccccccc};   // 1180: an address; xor eax,eax; mov eax,[10001000]
    for (std::size_t i = 0; i < std::size(held); ++i) put32(file, 0x380 + 4 * i, held[i]);
    put32(file, 0x440, 0x10001180);
    put32(file, 0x98 + 96 + 5 * 8, 0x11c0);
    put32(file, 0x98 + 96 + 5 * 8 + 4, 24);
    put32(file, 0x3c0, 0x1000);
    put32(file, 0x3c4, 12);
    put16(file, 0x3c8, 0x3180);
    put16(file, 0x3ca, 0x3187);
    put32(file, 0x3cc, 0x2000);
    put32(file, 0x3d0, 12);
    put16(file, 0x3d4, 0x3040);
    f.image = formats::pe::Image::parse(file);
    f.evidence.string_at = [](std::uint32_t) -> std::optional<pn::Text> { return std::nullopt; };
    f.evidence.is_code = [](std::uint32_t at) { return at < 0x10001180 || at >= 0x100011a0; };
    f.evidence.symbols = {{0x10001180, "_c_mem"}, {0x10002040, "_Table"}, {0x10002050, "_Numbers"}};
    f.add(0x10001000, "Alloc", "int4 Alloc(int4 a1)\n\n{\n  return 0x10001180;\n}");
    const std::string data = pn::write(f.program, f.evidence).data_file;
    CB_CHECK(has(data, "int4 c_mem = (int4)Alloc;"));
});

// Windows NT 4's libraries: tables among the code with breakpoints between them, a place counted from a table, and the runtime library's `p - _iob`.
CB_TEST("source.plain_names.addresses_of_a_program_that_moves", [] {
    Fixture f;
    Bytes file = program_file();
    put32(file, 0x98 + 28, 0x10000000);
    const std::uint32_t pieces[] = {0x10001000, 0x10001100, 0xcccccccc, 0xcccccccc,        // 1180: a table of functions
                                    0x00000000, 0xffffffff, 0x000000c3, 0xcccccccc,        // 1190: a table that begins with zeros
                                    0xc3c0335b, 0xcccccccc};                               // 11a0: code that nothing is seen to call
    for (std::size_t i = 0; i < std::size(pieces); ++i) put32(file, 0x380 + 4 * i, pieces[i]);
    for (std::uint32_t i = 0; i < 2; ++i) put32(file, 0x440 + 4 * i, 0x10001000);
    const std::uint32_t named[] = {0x10001180, 0x10001190, 0x100011a0, 0x10002050};   // (what its code has, by numbers in its data)
    for (std::uint32_t i = 0; i < 4; ++i) put32(file, 0x480 + 4 * i, named[i]);
    put32(file, 0x98 + 96 + 5 * 8, 0x11c0);
    put32(file, 0x98 + 96 + 5 * 8 + 4, 32);
    put32(file, 0x3c0, 0x1000);
    put32(file, 0x3c4, 12);
    put16(file, 0x3c8, 0x3180);
    put16(file, 0x3ca, 0x3184);
    put32(file, 0x3cc, 0x2000);
    put32(file, 0x3d0, 20);
    for (std::uint32_t i = 0; i < 6; ++i) put16(file, 0x3d4 + 2 * i, static_cast<std::uint16_t>(0x3000 + (i < 2 ? 0x40 + 4 * i : 0x80 + 4 * (i - 2))));
    f.image = formats::pe::Image::parse(file);
    f.evidence.string_at = [](std::uint32_t) -> std::optional<pn::Text> { return std::nullopt; };
    f.evidence.is_code = [](std::uint32_t at) { return at < 0x10001180 || at >= 0x100011b0; };
    f.evidence.symbols = {{0x10002040, "_Table"}, {0x10002050, "_Numbers"}, {0x10002080, "_Places"}};
    f.add(0x10001140, "Use", "int4 Use(int4 a1)\n\n{\n  *(int4 *)a1 = 0x10001180;\n  g(0x10001190,0x100011a0);\n  h(0x10002058);\n  return (a1 + -0x10002050 >> 5) + (a1 - 0x10002050) + (a1 + 0xefffdfb0);\n}");
    const std::string data = pn::write(f.program, f.evidence).data_file;
    CB_CHECK(!f.says("0x10001180") && !f.says("0x10001190") && !f.says("0x10002058"));
    CB_CHECK(f.says("0x100011a0"));
    CB_CHECK(f.says("h(((int4)((char *)Numbers + 0x8)))"));
    CB_CHECK(f.says("return (a1 - (int4)Numbers >> 5) + (a1 - (int4)Numbers) + (a1 - (int4)Numbers);"));
});

// A table whose first index is a command's number lies outside the program when that is taken off its address. Task Manager of Windows NT 4: its update speeds.
CB_TEST("source.plain_names.a_table_whose_first_index_takes_it_out_of_the_program", [] {
    Fixture f;
    Bytes file = program_file();
    put32(file, 0x98 + 28, 0x10000000);
    for (std::uint32_t i = 0; i < 2; ++i) put32(file, 0x440 + 4 * i, 0x10001000);
    put32(file, 0x480, 0x10002050 - 0x9c56 * 4);   // (what its code has, by numbers in its data)
    put32(file, 0x484, 0x10002050);
    put32(file, 0x98 + 96 + 5 * 8, 0x11c0);
    put32(file, 0x98 + 96 + 5 * 8 + 4, 16);
    put32(file, 0x3c0, 0x2000);
    put32(file, 0x3c4, 16);
    put16(file, 0x3c8, 0x3040);
    put16(file, 0x3ca, 0x3044);
    put16(file, 0x3cc, 0x3080);
    put16(file, 0x3ce, 0x3084);
    f.image = formats::pe::Image::parse(file);
    f.evidence.string_at = [](std::uint32_t) -> std::optional<pn::Text> { return std::nullopt; };
    f.evidence.symbols = {{0x10002040, "_Table"}, {0x10002050, "_Speeds"}, {0x10002080, "_Places"}};
    f.add(0x10001140, "Command", "int4 Command(int4 a1)\n\n{\n  switch(a1) {\n  case 0x9c47:\n    return 0;\n  case 0x9c52:\n    return 2;\n  case 0x9c56:\n  case 0x9c57:\n    return *(int4 *)(a1 * 4 + 0xffdaef8);\n  }\n  return 1;\n}");   // (0x9c52 leads to Table)
    f.add(0x10001160, "Above", "int4 Above(int4 a1)\n\n{\n  if (0x9c55 < a1) {\n    return *(int4 *)(a1 * 4 + 0xffdaef8);\n  }\n  return 1;\n}");
    f.add(0x10001180, "Below", "int4 Below(int4 a1)\n\n{\n  if (a1 < 0x9c5a) {\n    return *(int4 *)(a1 * 4 + 0xffdaef8);\n  }\n  return 1;\n}");
    f.add(0x100011a0, "Short", "int4 Short(int4 a1)\n\n{\n  if ((int2)a1 == -0x63a8) {\n    return *(int4 *)((a1 & 0xffff) * 4 + 0xffdaef8);\n  }\n  return 1;\n}");   // (0x9c58)
    const std::string data = pn::write(f.program, f.evidence).data_file;
    CB_CHECK(!f.says("0xffdaef8"));
    CB_CHECK(f.says("return *(int4 *)(a1 * 4 + ((int4)((char *)Speeds - 0x27158)));"));
    CB_CHECK(!f.says("(char *)Table") && !f.says("(char *)Places"));
});

CB_TEST("source.plain_names.tables_among_the_code_and_places_beside_a_table", [] {
    Fixture f;
    Bytes file = program_file();
    for (std::uint32_t i = 0; i < 4; ++i) put32(file, 0x380 + 4 * i, 0x100 + i);   // (at 0x401180, where nothing is run)
    for (std::uint32_t i = 0; i < 2; ++i) put32(file, 0x3a0 + 4 * i, i == 0 ? 0xcccc1eeb : 0xcccccccc);   // (at 0x4011a0: a jump over padding, which nothing is seen to call)
    f.image = formats::pe::Image::parse(file);
    f.evidence.is_code = [](std::uint32_t at) { return at < 0x401180 || (at >= 0x401190 && at < 0x4011a0) || at >= 0x4011a8; };
    f.evidence.symbols = {{0x401180, "_Ids"}, {0x402000, "_szCannot"}, {0x402020, "_szSize"}, {0x402040, "_Table"}, {0x402050, "_Numbers"}, {0x402070, "_cDone"}, {0x402200, "_cUsers"}};
    f.add(0x401140, "Walk", "int4 Walk(int4 a1)\n\n{\n  int4 *p;\n  p = (int4 *)0x402050;\n  while (p < (int4 *)0x402070) {\n    p = p + 1;\n  }\n  p = (int4 *)0x402044;\n  do {\n    p = p + 2;\n  } while (p < (int4 *)0x402054);\n  _initterm(0x402050,0x402070);\n  sub_001080(0x402050,0x402070);\n"
                            "  if (a1 < 2) {\n    return *(int4 *)(a1 * 4 + 0x401180);\n  }\n  return *(int4 *)(a1 * 4 + 0x402048) + *(int4 *)0x4011a0;\n}");
    const std::string data = pn::write(f.program, f.evidence).data_file;
    CB_CHECK(has(data, "Ids[4] = {\n    0x100, 0x101, 0x102, 0x103\n};"));
    CB_CHECK(f.says("(a1 * 4 + (int4)Ids)"));
    CB_CHECK(f.says("*(int4 *)0x4011a0"));
    CB_CHECK(f.says("p < (int4 *)((int4)((char *)Numbers + 0x20))"));      // the end of the table, wherever what follows it lies
    CB_CHECK(f.says("p < (int4 *)((int4)((char *)Table + 0x14))"));        // (a walk over second members ends behind the table)
    CB_CHECK(f.says("((int4)Numbers,(int4)&cDone)") || f.says("((int4)Numbers,(int4)cDone)"));   // (two variables)
    CB_CHECK(f.says("_initterm((int4)Numbers,((int4)((char *)Numbers + 0x20)))"));   // (the same as the end of a range)
    CB_CHECK(f.says("(a1 * 4 + ((int4)((char *)Table + 0x8)))"));          // (inside a table: that table, though the next one starts two numbers on)
});
