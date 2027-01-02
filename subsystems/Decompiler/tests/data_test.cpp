// Tests of build/data: a module's initialised data as C. The real-module cases compare with recorded goldens
// (their contents were read through by hand: the object layouts, the pointers, the unresolved list). The rest is written: the text of an object,
// the cut of pieces, the rewrites of a header and a function, the layout check, and damaged input.
//
// Notes:
//   * relocate_header: a constant of more than 64 bits is left alone and not listed in `lost` (no real header has one).
//   * a far-pointer relocation in the last two bytes of a segment cannot be written past the segment's end: the bytes there are
//     cleared and no more.
//   * layout_holds is false for an object file that cannot be read.
#include "decompile/data.hpp"
#include "decompile/describe.hpp"

#include <format>

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

// (a container is compared with ==; the failure message of CB_CHECK_EQ cannot render one)
#define CHECK_SAME(a, ...) CB_CHECK((a) == (__VA_ARGS__))

namespace {

using namespace cb;
using namespace cb::decompile::data;
namespace pe = cb::formats::pe;
namespace ne = cb::formats::ne;

std::string golden(const std::string& name) {
    return fs::read_text(testing::data_path("build/testdata/" + name));
}

pe::Image image(const std::string& name) {
    return pe::Image::open(testing::data_path("formats/testdata/" + name));
}
ne::Module module(const std::string& name) {
    return ne::Module::open_file(testing::data_path("formats/testdata/" + name));
}

// The stand-in for the reconstructed functions that the goldens were made with: every address in .text has one.
FunctionAt32 functions_in_text(const pe::Image& img) {
    std::uint64_t lo = 0, hi = 0;
    for (const pe::Section& s : img.sections()) {
        if (s.name == ".text") {
            lo = img.header().image_base + s.virtual_address;
            hi = lo + s.virtual_size;
        }
    }
    return [lo, hi](std::uint64_t va) -> std::optional<std::string> {
        if (lo <= va && va < hi)
            return std::format("fn_{:x}", va);
        return std::nullopt;
    };
}

// In a 16-bit module the code segments have functions, and the even segments a symbol.
Names16 names_of(const ne::Module& m) {
    std::set<std::uint16_t> code;
    for (const ne::Segment& s : m.segments()) {
        if (!s.is_data())
            code.insert(s.index);
    }
    Names16 names;
    names.function_at = [code](Address16 a) -> std::optional<std::string> {
        if (code.contains(a.segment))
            return std::format("fn_{}_{:04x}", a.segment, a.offset);
        return std::nullopt;
    };
    names.segment_symbol = [](std::uint16_t seg) -> std::optional<std::string> {
        if (seg % 2 == 0)
            return std::format("seg_{}", seg);
        return std::nullopt;
    };
    return names;
}

// The one-per-line description of a Data that the goldens hold.
std::string summary(const Data& d) {
    std::string out = std::format("pointers={} size={} movable={}\n", d.pointers, d.size, d.movable ? "True" : "False");
    for (const Section& s : d.sections)
        out += std::format("section {} {} {:x} {}\n", s.number, s.name, s.va, s.size);
    for (const Part& p : d.parts)
        out += std::format("part {} {:x} {} {}\n", p.symbol, p.va, p.size, p.section);
    for (const Unresolved& u : d.unresolved)
        out += std::format("unresolved {} | {}\n", u.where, u.why);
    for (const auto& [symbol, import] : d.imports) {
        const std::string by = std::holds_alternative<std::uint16_t>(import.by)
                                   ? "#" + std::to_string(std::get<std::uint16_t>(import.by))
                                   : std::get<std::string>(import.by);
        out += std::format("import {} {} {}\n", symbol, import.module, by);
    }
    for (const auto& [at, name] : d.exported)
        out += std::format("exported {} {:x} {}\n", at.first, at.second, name);
    for (const auto& [off, name] : d.cuts)
        out += std::format("cut {:x} {}\n", off, name);
    return out;
}

void check_data(const Data& d, const std::string& stem, bool with_declarations) {
    CB_CHECK_EQ(d.source, golden(stem + ".golden.c"));
    CB_CHECK_EQ(summary(d), golden(stem + ".golden.txt"));
    if (with_declarations)
        CB_CHECK_EQ(d.declarations, golden(stem + ".golden.decl"));
}

} // namespace

// ---- the text of an object ---------------------------------------------------------------------------------------

CB_TEST("decompile.data.object_text", [] {
    const std::vector<Piece> pieces{ByteRun{0, {0x41, 0x2A, 0x2F, 0x5C, 0x7F, 0x20}},
                                    PointerCell{6, "void *", "(void *)f", ""},
                                    PointerCell{10, "uint2", "(uint2)X", "a note"}, ZeroRun{14, 100}};
    const std::string c = object("layout_of_x", "x", pieces);
    CB_CHECK_EQ(c, "#pragma pack(push, 1)\n"
                   "struct layout_of_x {\n"
                   "    uint1 b_00000[6];\n"
                   "    void * p_00006;\n"
                   "    uint2 p_0000a;\n"
                   "    uint1 z_0000e[100];\n"
                   "};\n"
                   "#pragma pack(pop)\n"
                   "struct layout_of_x x = {\n"
                   "    {\n" +
                       std::format("        {:<96}/* A....  */\n", "0x41,0x2a,0x2f,0x5c,0x7f,0x20,") +
                       "    },\n"
                       "    (void *)f,\n"
                       "    (uint2)X,    /* a note */\n"
                       "};\n"); // (the bytes' comment shows the printable ones, not * / \ ; the trailing zeros have no
                                // initialiser)
});

CB_TEST("decompile.data.object_placement", [] {
    const std::vector<Piece> just_zeros{ZeroRun{0, 70}};
    const std::string z = object("s", "n", just_zeros, true);
    CB_CHECK(z.find("struct s __far n = {\n    { 0 },\n};\n") != std::string::npos); // alone, it keeps its initialiser
    const std::vector<Piece> some{ByteRun{0, {1}}};
    CB_CHECK(object("s", "n", some, false, "CODEBREAKER_SEGMENT_3")
                 .find("struct s __based(__segname(\"CODEBREAKER_SEGMENT_3\")) n = {") != std::string::npos);
});

CB_TEST("decompile.data.rows_are_sixteen_bytes", [] {
    Bytes b(40);
    for (std::size_t i = 0; i < b.size(); ++i)
        b[i] = static_cast<std::uint8_t>('a' + i);
    const std::vector<Piece> pieces{ByteRun{0, b}};
    const std::string c = object("s", "n", pieces);
    CB_CHECK_EQ(text::split(c, '\n').size(), 13u); // 3 rows of values among the lines of the struct, and the empty end
    CB_CHECK(c.find("/* abcdefghijklmnop */") != std::string::npos);
    CB_CHECK(c.find("/* qrstuvwxyz{|}~.. */") != std::string::npos); // 0x7F and 0x80 are not printable
    CB_CHECK(c.find("/* ........ */") != std::string::npos);
});

// ---- cutting an object into pieces --------------------------------------------------------------------------------

CB_TEST("decompile.data.pieces_long_zero_runs_and_pointers", [] {
    Bytes blob(300, 0);
    blob[0] = 7;
    blob[10] = 8;
    blob[200] = 9;
    // bytes 1..9 (9 zeros) are no run; 11..149 (139) is; the pointer cuts it; 154..199 (46) is no run; 201..299 (99) is
    const Pointers pointers{{150, {4, "void *", "p", ""}}};
    const std::vector<Piece> out = cut_pieces(blob, 300, pointers);
    // bytes 0..10, zeros 11..149, the pointer at 150, bytes 154..200, zeros 201..299
    CB_CHECK_EQ(out.size(), 5u);
    CB_CHECK(std::get<ByteRun>(out[0]).bytes.size() == 11 && std::get<ByteRun>(out[0]).offset == 0);
    CB_CHECK(std::get<ZeroRun>(out[1]).offset == 11 && std::get<ZeroRun>(out[1]).count == 139);
    CB_CHECK(std::get<PointerCell>(out[2]).offset == 150);
    CB_CHECK(std::get<ByteRun>(out[3]).offset == 154 &&
             std::get<ByteRun>(out[3]).bytes.size() == 47); // 46 zeros and the 9
    CB_CHECK(std::get<ZeroRun>(out[4]).offset == 201 && std::get<ZeroRun>(out[4]).count == 99);
});

CB_TEST("decompile.data.pieces_pad_a_short_blob_and_skip_overlaps", [] {
    // the blob is shorter than the object: the rest is zeros, as long runs
    const std::vector<Piece> padded = cut_pieces(Bytes{1, 2, 3}, 200, {});
    CB_CHECK_EQ(padded.size(), 2u);
    CB_CHECK(std::get<ByteRun>(padded[0]).bytes == (Bytes{1, 2, 3}));
    CB_CHECK(std::get<ZeroRun>(padded[1]).offset == 3 && std::get<ZeroRun>(padded[1]).count == 197);
    // a pointer that begins inside the one before is left out
    const Pointers overlapping{{4, {4, "T", "a", ""}}, {6, {4, "T", "b", ""}}, {8, {4, "T", "c", ""}}};
    const std::vector<Piece> out = cut_pieces(Bytes(12, 1), 12, overlapping);
    std::vector<std::string> names;
    for (const Piece& p : out) {
        if (const auto* c = std::get_if<PointerCell>(&p))
            names.push_back(c->expression);
    }
    CHECK_SAME(names, (std::vector<std::string>{"a", "c"}));
    CB_CHECK(cut_pieces({}, 0, {}).empty());
    // a pointer that runs past the end of the object
    CB_CHECK_EQ(cut_pieces(Bytes(6, 1), 6, Pointers{{4, {4, "T", "a", ""}}}).size(), 2u);
});

// ---- 32-bit modules ------------------------------------------------------------------------------------------------

CB_TEST("decompile.data.data32_lz32", [] {
    const pe::Image img = image("lz32.dll");
    check_data(data32(img, "LZ32.DLL", functions_in_text(img)), "data_lz32_dll", true);
});

CB_TEST("decompile.data.data32_desk_cpl", [] {
    const pe::Image img = image("desk.cpl");
    check_data(data32(img, "desk.cpl", functions_in_text(img)), "data_desk_cpl", true);
});

// comcat.dll has a .rdata of tables of pointers (66 of them) and a .data: two carried sections, and pointers that point
// into the other one
CB_TEST("decompile.data.data32_comcat", [] {
    const pe::Image img = image("comcat.dll");
    const Data d = data32(img, "comcat.dll", functions_in_text(img));
    check_data(d, "data_comcat_dll", true);
    CB_CHECK_EQ(d.sections.size(), 2u);
    CB_CHECK(d.movable);
    CB_CHECK(d.unresolved.empty());
});

CB_TEST("decompile.data.data32_exported_names_cut_a_section", [] {
    const pe::Image img = image("lz32.dll");
    const std::uint64_t base = img.header().image_base;
    const Data d =
        data32(img, "lz32.dll", functions_in_text(img), {{base + 0x2010, "g_exported"}, {base + 0x2040, "g_second"}});
    check_data(d, "data_lz32_named", true);
    CB_CHECK_EQ(d.parts.size(), 3u);
    // the cut at the very start of a section names that part too; one outside every section is ignored
    const Data e =
        data32(img, "lz32.dll", functions_in_text(img), {{base + 0x2000, "g_first"}, {base + 0x9000, "g_nowhere"}});
    CB_CHECK_EQ(e.parts.size(), 1u);
    CB_CHECK_EQ(e.parts[0].symbol, "g_first");
});

CB_TEST("decompile.data.data32_without_function_names", [] {
    // no function_at: every pointer into the code is unresolved
    const pe::Image img = image("lz32.dll");
    const Data d = data32(img, "lz32.dll", nullptr);
    CB_CHECK_EQ(d.pointers, 0u);
    CB_CHECK_EQ(d.unresolved.size(), 2u);
    CB_CHECK(d.unresolved[0].why.find("neither a reconstructed function nor carried data") != std::string::npos);
    // an empty answer is no answer
    const Data e = data32(img, "lz32.dll", [](std::uint64_t) -> std::optional<std::string> { return std::string(); });
    CB_CHECK_EQ(e.unresolved.size(), 2u);
});

CB_TEST("decompile.data.data32_carries_what_the_code_section_holds", [] {
    // a text between two functions, used by a function's C, is carried up to the next function; a function's own address is not
    const pe::Image img = image("lz32.dll");
    const std::uint64_t lo = img.header().image_base + 0x1000;
    ReadOnly used;
    used.starts = {lo + 0x200, lo, lo + 0x100};
    used.wanted = {lo + 0x40, lo + 0x20, lo + 0x100, lo + 0x9000000};
    const Data plain = data32(img, "lz32.dll", nullptr), d = data32(img, "lz32.dll", nullptr, {}, &used);
    const auto part = std::find_if(d.parts.begin(), d.parts.end(), [](const Part& p) { return p.apart; });
    CB_CHECK(part != d.parts.end());
    if (part == d.parts.end()) return;
    CB_CHECK_EQ(part->va, lo + 0x20);
    CB_CHECK_EQ(part->size, 0xe0u);
    CB_CHECK_EQ(std::count_if(d.parts.begin(), d.parts.end(), [](const Part& p) { return p.apart; }), 1);
    CB_CHECK(!plain.place(lo + 0x40).has_value());
    CB_CHECK_EQ(d.place(lo + 0x40).value_or(""), "((char *)&codebreaker_code_data_1_20 + 0x20)");
    CB_CHECK(!d.place(lo + 0x100).has_value());
    // (the address behind it is its own end: a loop over the table compares with it)
    CB_CHECK(d.ends_at(lo + 0x100, true) == &*part);
    CB_CHECK(d.ends_at(lo + 0x100, false) == nullptr);
    CB_CHECK(d.ends_at(lo + 0xff, true) == nullptr);
});

// DESK.CPL keeps its module handle in .idata, in front of the imports: the linker that makes the imports anew would leave it out.
CB_TEST("decompile.data.data32_carries_a_variable_in_front_of_the_imports", [] {
    const pe::Image img = image("desk.cpl");
    const ReadOnly used;
    const Data plain = data32(img, "desk.cpl", nullptr), d = data32(img, "desk.cpl", nullptr, {}, &used);
    const auto part = std::find_if(d.parts.begin(), d.parts.end(), [](const Part& p) { return p.alone; });
    CB_CHECK(part != d.parts.end());
    if (part == d.parts.end()) return;
    const std::uint64_t handle = img.header().image_base + 0x3000;
    CB_CHECK_EQ(part->va, handle);
    CB_CHECK(!plain.place(handle).has_value());
    CB_CHECK(d.place(handle).has_value());
    for (const pe::Import& i : img.imports()) CB_CHECK(!d.place(i.slot_va).has_value());   // (the imports themselves are the linker's)
});

// SHDOCVW's `mov [ebx*4 + 7153af54h], eax` names a place behind its code, in what fills the file's last page up: carried with the code, it could not be written.
CB_TEST("decompile.data.data32_carries_nothing_from_behind_a_code_sections_end", [] {
    const pe::Image img = image("lz32.dll");
    const auto sections = img.sections();
    const auto code = std::find_if(sections.begin(), sections.end(), [](const pe::Section& s) { return s.is_code(); });
    CB_CHECK(code != sections.end());
    if (code == sections.end()) return;
    CB_CHECK(code->virtual_size + 4 < code->raw_size);
    const std::uint64_t lo = img.header().image_base + code->virtual_address;
    ReadOnly used;
    used.starts = {lo};
    used.wanted = {lo + code->virtual_size + 4};
    const Data d = data32(img, "lz32.dll", nullptr, {}, &used);
    CB_CHECK(std::ranges::none_of(d.parts, &Part::apart));
});

CB_TEST("decompile.data.relocated_words_and_address_constants", [] {
    const pe::Image img = image("lz32.dll");
    const RelocatedWords words = relocated_words(img);
    std::string text;
    for (const auto& [va, value] : words)
        text += std::format("word {:x} {:x}\n", va, value);
    const std::uint64_t lo = img.header().image_base + 0x1000;
    const std::vector<std::uint64_t> starts{lo + 0x300, lo, lo + 0x200, lo + 0x100}; // any order
    const auto constants = address_constants(img, starts);
    CB_CHECK_EQ(constants.size(), 4u);
    for (const std::uint64_t s : {lo, lo + 0x100, lo + 0x200, lo + 0x300}) {
        text += std::format("constants {:x}", s);
        for (const std::uint64_t a : constants.at(s))
            text += std::format(" {:x}", a);
        text += "\n";
    }
    CB_CHECK_EQ(text, golden("data_lz32_words.golden.txt"));
    CB_CHECK(address_constants(img, {}).empty());
});

// ---- rewriting the header and the functions ---------------------------------------------------------------------

CB_TEST("decompile.data.relocate_header_and_text_of_lz32", [] {
    const pe::Image img = image("lz32.dll");
    const std::uint64_t base = img.header().image_base;
    const FunctionAt32 functions = functions_in_text(img);
    const Data d = data32(img, "lz32.dll", functions, {{base + 0x2010, "g_exported"}, {base + 0x2040, "g_second"}});
    const std::uint64_t va0 = d.parts[0].va, lo = base + 0x1000;

    const std::string header =
        std::format("#define g_a (*(int *)0x{:x})\n#define g_b (*(char *)0x{:x})\nint helper(void);\n"
                    "#define g_far (*(int *)0x{:x})\n#define g_upper (*(int *)0x{:X})\n",
                    va0 + 4, va0 + 0x44, 0x7fff0000, va0);
    const Relocated h = relocate_header(header, d);
    std::string shown = h.text + "LOST";
    for (const std::uint64_t x : h.lost)
        shown += std::format(" {:x}", x);
    CB_CHECK_EQ(shown + "\n", golden("data_lz32_header.golden.txt"));

    const std::string body = std::format(
        "int f(void) {{ int a = *(int *)0x{:x}; int b = x-0x{:x}; int c = -0x{:x}; int d = 0x{:x}; int e = 0x{:x}U; "
        "int g = 0x{:x}; return v.0x{:x} + 0x{:x}; }}\n",
        va0 + 4, va0 + 8, (1ull << 32) - (lo + 8), lo + 0x10, va0 + 0x44, 0x12345, va0, lo + 0x20);
    const std::string text = std::format("static int pre = 0x{:x};\n", va0 + 4) + body;
    const std::set<std::uint64_t> addresses{va0 + 4,   va0 + 8,   va0 + 0x44, lo + 8,
                                            lo + 0x10, lo + 0x20, 0x12345,    0x55550000};
    const Relocated t = relocate_text(text, addresses, d, functions);
    std::string both = "INPUT\n" + text + "OUTPUT\n" + t.text + "LOST";
    for (const std::uint64_t x : t.lost)
        both += std::format(" {:x}", x);
    CB_CHECK_EQ(both + "\n", golden("data_lz32_text.golden.txt"));
});

CB_TEST("decompile.data.relocate_text_rules", [] {
    Data d;
    d.parts = {{"codebreaker_data_2", 0x1000, 0x100, 2}};
    const FunctionAt32 fn = [](std::uint64_t va) -> std::optional<std::string> {
        if (va == 0x2000)
            return "f2";
        if (va == 0x3000)
            return std::string(); // an empty name is none
        return std::nullopt;
    };
    const std::set<std::uint64_t> addresses{0x1010, 0x2000, 0x3000, 0xFFFFE000, 0x4000, 0x1ABC + 0x100};
    const std::string in =
        "void f() { a = 0x1010; b = 0x2000; c = -0x1010; d = 0x1010L; e = 0x1010 + 0x1ABC; g = 0X1010; h = x0x1010; "
        "k = 0x00001010; m = 0x100001010; n = -0x100000000; p = -0xFFFFEFF0; q = (0x2000); r = 0x3000; s=.0x2000; "
        "t=-0x2000;"
        " u = 0x1010,0x1010;}";
    const std::string place = "((int4)((char *)&codebreaker_data_2 + 0x10))";
    const Relocated r = relocate_text(in, addresses, d, fn);
    CB_CHECK_EQ(r.text, "void f() { a = " + place + "; b = ((int4)f2); c = -0x1010; d = 0x1010L; e = " + place +
                            " + 0x1ABC; g = 0X1010; h = x0x1010; k = " + place +
                            "; m = 0x100001010; n = -0x100000000; p = " + place +
                            "; q = (((int4)f2)); r = 0x3000; s=.0x2000; t=-0x2000; u = " + place + "," + place + ";}");
    CHECK_SAME(r.lost,
               (std::vector<std::uint64_t>{0x3000, 0xFFFFE000})); // addresses that are neither functions nor data
    // ... an unsigned one too (`(xunknown1 *)(n * 0xc + 0x40d368U)`: a program's list of signals)
    const Relocated number = relocate_text("{ a = 0x1010U; b = 0x5010U; c = 0x1010UL; }", addresses, d, fn);
    CB_CHECK_EQ(number.text, "{ a = ((uint4)((char *)&codebreaker_data_2 + 0x10)); b = 0x5010U; c = 0x1010UL; }");
    CB_CHECK(number.words.contains("0x1010U"));
    // only the text after the first `{` is rewritten; without one nothing is
    CB_CHECK_EQ(relocate_text("no braces 0x1010", addresses, d, fn).text, "no braces 0x1010");
    CB_CHECK_EQ(relocate_text("x { }", addresses, d, fn).text, "x { }");
    CB_CHECK_EQ(relocate_text("int x = 0x1010; { y = 0x1010; }", addresses, d, fn).text,
                "int x = 0x1010; { y = " + place + "; }");
    CB_CHECK(relocate_text("", addresses, d, fn).text.empty());
    // an address taken away is written as its negative (MSVCRT40's number of a stream: `stream + 0x82944a10 >> 5`)
    d.parts = {{"_iob", 0x7d6bb5f0, 0x260, 2}};
    const Relocated away = relocate_text("{ x = a + 0x82944a10; y = a + -0x7d6bb5f0; z = 0x82900000; }", {0x7d6bb5f0}, d, fn, 0x7d671000, 0x7d6d0000);
    CB_CHECK_EQ(away.text, "{ x = a + (-(int4)((char *)&_iob + 0x0)); y = a + (-(int4)((char *)&_iob + 0x0)); z = 0x82900000; }");
    CB_CHECK(away.lost.empty());
    d.parts = {{"codebreaker_data_2", 0x1000, 0x100, 2}};
    // an address not among the function's own is not an address
    CB_CHECK_EQ(relocate_text("{ 0x1010 }", {}, d, fn).text, "{ 0x1010 }");
    // ... unless the module's bounds are given: beside one of the function's own it is (`[esi + table - 1]` with ESI from 1), else it is lost
    const Relocated near = relocate_text("{ p[i + -0xFFFFEFF0] = 0x7; }", {0x100F}, d, fn, 0x1000, 0x9000);
    CB_CHECK_EQ(near.text, "{ p[i + " + place + "] = 0x7; }");
    CB_CHECK(near.lost.empty());
    CHECK_SAME(relocate_text("{ x = 0x1010; }", {0x8000}, d, fn, 0x1000, 0x9000).lost, (std::vector<std::uint64_t>{0x1010}));
});

CB_TEST("decompile.data.relocate_header_rules", [] {
    Data d;
    d.parts = {{"codebreaker_data_2", 0x1000, 0x100, 2}};
    d.declarations = "DECL\n";
    const std::string in =
        "#define A (*(int *)0x1010)\n#define B (*(char **)0x2000)\n#define  C (*(int *)0x1010)\n#define D (*(int "
        "*)0x1010) \n"
        "#define E (*(int*)0x1010)\n#define F (*(unsigned int *)0xdeadbeefdeadbeefdead)\n#define G (*( *)0x1010)\n"
        "#define H (*(*)0x1010)\n#define I (*(int *)0x01010)\r\n#define J (*(int *)0x1010)\r\nlast #define K (*(int "
        "*)0x10ff)";
    const Relocated r = relocate_header(in, d);
    const std::string place = "((char *)&codebreaker_data_2 + 0x10)";
    CB_CHECK_EQ(r.text,
                "DECL\n#define A (*(int *)" + place +
                    ")\n#define B (*(char **)0x2000)\n#define  C (*(int *)0x1010)\n"
                    "#define D (*(int *)0x1010) \n#define E (*(int*)" +
                    place +
                    ")\n"
                    "#define F (*(unsigned int *)0xdeadbeefdeadbeefdead)\n#define G (*( *)" +
                    place + ")\n#define H (*(*)" + place +
                    ")\n#define I (*(int *)0x01010)\r\n#define J (*(int *)0x1010)\r\nlast #define K (*(int *)0x10ff)");
    CHECK_SAME(r.lost,
               (std::vector<std::uint64_t>{0x2000})); // (a constant past 64 bits is left alone, not listed)
    CB_CHECK_EQ(relocate_header("", d).text, "DECL\n");
});

// ---- the layout check --------------------------------------------------------------------------------------------

namespace {

// A tiny OMF object: one segment and the publics `names` (name, offset); `segment` for each (1-based; 0: absolute).
struct Pub {
    std::string name;
    int offset;
    int segment;
};
Bytes omf_object(const std::vector<Pub>& publics) {
    Bytes out;
    auto record = [&](std::uint8_t type, const Bytes& body) {
        Bytes r{type, static_cast<std::uint8_t>((body.size() + 1) & 0xFF),
                static_cast<std::uint8_t>((body.size() + 1) >> 8)};
        r.insert(r.end(), body.begin(), body.end());
        std::uint8_t sum = 0;
        for (const std::uint8_t b : r)
            sum = static_cast<std::uint8_t>(sum + b);
        r.push_back(static_cast<std::uint8_t>(0 - sum));
        out.insert(out.end(), r.begin(), r.end());
    };
    auto name = [](const std::string& s) {
        Bytes b{static_cast<std::uint8_t>(s.size())};
        b.insert(b.end(), s.begin(), s.end());
        return b;
    };
    record(0x80, name("data.c"));
    Bytes lnames = name("");
    for (const std::string s : {"_DATA", "DATA", "_BSS"}) {
        const Bytes n = name(s);
        lnames.insert(lnames.end(), n.begin(), n.end());
    }
    record(0x96, lnames);
    record(0x98, {0x48, 0x00, 0x01, 2, 3, 1}); // SEGDEF: _DATA, class DATA, 0x100 bytes
    record(0x98, {0x48, 0x00, 0x01, 4, 3, 1}); // SEGDEF: _BSS
    for (const auto& [n, offset, segment] : publics) {
        const auto off = static_cast<std::uint16_t>(offset);
        const auto seg = static_cast<std::uint8_t>(segment);
        Bytes body{0, seg};
        if (seg == 0) {
            body.push_back(0);
            body.push_back(0);
        }
        const Bytes nm = name(n);
        body.insert(body.end(), nm.begin(), nm.end());
        body.push_back(static_cast<std::uint8_t>(off & 0xFF));
        body.push_back(static_cast<std::uint8_t>(off >> 8));
        body.push_back(0); // type index
        record(0x90, body);
    }
    record(0x8A, {0x00}); // MODEND
    return out;
}

Data parts_of(std::initializer_list<Part> parts) {
    Data d;
    d.parts = parts;
    return d;
}

} // namespace

CB_TEST("decompile.data.layout_holds", [] {
    const Data d = parts_of({{"a", 0x1000, 16, 2}, {"b", 0x1010, 48, 2}, {"c", 0x1040, 8, 2}, {"x", 0x9000, 4, 3}});
    // each part where the original has it, relative to the first part of its section
    CB_CHECK(layout_holds(omf_object({{"_a", 0x20, 1}, {"_b", 0x30, 1}, {"_c", 0x60, 1}, {"_x", 0x4, 2}}), d));
    // a part moved (a gap the compiler put in)
    CB_CHECK(!layout_holds(omf_object({{"_a", 0x20, 1}, {"_b", 0x34, 1}, {"_c", 0x64, 1}, {"_x", 0, 2}}), d));
    // in another segment than the first part of its section
    CB_CHECK(!layout_holds(omf_object({{"_a", 0x20, 1}, {"_b", 0x30, 2}, {"_c", 0x60, 1}, {"_x", 0, 2}}), d));
    // a part the object does not define
    CB_CHECK(!layout_holds(omf_object({{"_a", 0x20, 1}, {"_b", 0x30, 1}, {"_x", 0, 2}}), d));
    // the last definition of a name wins
    CB_CHECK(layout_holds(
        omf_object({{"_a", 0x99, 1}, {"_a", 0x20, 1}, {"_b", 0x30, 1}, {"_c", 0x60, 1}, {"_x", 7, 1}}), d));
    // no parts: nothing to disprove
    CB_CHECK(layout_holds(omf_object({}), Data{}));
    // absolute symbols (no segment) compare as a segment of their own
    CB_CHECK(layout_holds(omf_object({{"_a", 0x20, 0}, {"_b", 0x30, 0}, {"_c", 0x60, 0}, {"_x", 1, 1}}), d));
});

CB_TEST("decompile.data.layout_holds_damaged_object", [] {
    const Data d = parts_of({{"a", 0x1000, 16, 2}});
    const Bytes good = omf_object({{"_a", 0x20, 1}});
    CB_CHECK(layout_holds(good, d));
    CB_CHECK(!layout_holds({}, d));
    CB_CHECK(!layout_holds(Bytes{0x80, 0xFF, 0xFF, 1}, d));
    for (std::size_t cut = 0; cut + 1 < good.size(); cut += 3) { // truncated at many places: never a crash
        (void)layout_holds(ByteView(good).first(cut), d);
    }
});

// ---- 16-bit modules ------------------------------------------------------------------------------------------------

CB_TEST("decompile.data.data16_lzexpand", [] {
    const ne::Module m = module("lzexpand.dll");
    check_data(data16(m, names_of(m)), "data_lzexpand_dll", false);
});

CB_TEST("decompile.data.data16_charmap_with_and_without_carried_segments", [] {
    const ne::Module m = module("charmap.exe");
    check_data(data16(m, names_of(m)), "data_charmap_exe", false);
    check_data(data16(m, names_of(m), {1}), "data_charmap_exe_far", false);
});

CB_TEST("decompile.data.far_segments_import_everything", [] {
    const ne::Module m = module("lzexpand.dll");
    std::map<std::uint16_t, Bytes> segs;
    for (const ne::Segment& s : m.segments()) {
        if (s.index == 2 || s.index == 4)
            segs[s.index] = Bytes(m.data().begin() + s.file_offset, m.data().begin() + s.file_offset + s.length);
    }
    CB_CHECK_EQ(far_segments(segs, &m, names_of(m)), golden("data_lzexpand_dll_segments.golden.c"));
    // without the module there is nothing to fix up: the bytes as given
    CB_CHECK_EQ(far_segments(segs), golden("data_lzexpand_dll_segments_bare.golden.c"));
    CB_CHECK(far_segments({}).empty());
});

CB_TEST("decompile.data.far_segments_of_code_with_internal_fixups", [] {
    const ne::Module m = module("charmap.exe");
    std::map<std::uint16_t, Bytes> segs;
    for (const ne::Segment& s : m.segments())
        segs[s.index] = Bytes(m.data().begin() + s.file_offset, m.data().begin() + s.file_offset + s.length);
    CB_CHECK_EQ(far_segments(segs, &m, names_of(m)), golden("data_charmap_exe_segments.golden.c"));
});

CB_TEST("decompile.data.places_follow_chains", [] {
    auto reloc = [](std::uint16_t offset, std::uint8_t source, bool additive) {
        ne::Relocation r;
        r.source = source;
        r.flags = additive ? 4 : 0;
        r.offset = offset;
        r.target = ne::InternalRef{1, 0};
        return r;
    };
    Bytes blob(32, 0);
    blob[4] = 10; // 4 -> 10 -> 20 -> end
    blob[10] = 20;
    blob[20] = 0xFF, blob[21] = 0xFF;
    blob[24] = 0x34, blob[25] = 0x12; // an additive place: its word is the addend, and it ends the chain
    const std::vector<ne::Relocation> relocs{reloc(4, 3, false), reloc(24, 5, true), reloc(0xFFFF, 2, false),
                                             reloc(31, 2, false)};
    const std::vector<RelocationPlace> out = places(relocs, blob);
    CB_CHECK_EQ(out.size(), 4u);
    CB_CHECK(out[0].offset == 4 && out[0].source == 3 && out[0].addend == 0 && out[0].record == 0);
    CB_CHECK(out[1].offset == 10 && out[1].record == 0);
    CB_CHECK(out[2].offset == 20 && out[2].record == 0);
    CB_CHECK(out[3].offset == 24 && out[3].source == 5 && out[3].addend == 0x1234 && out[3].record == 1);
    // (the record at 0xFFFF is empty; the one at 31 has no second byte in the segment)
});

CB_TEST("decompile.data.places_survive_a_cyclic_chain", [] {
    ne::Relocation r;
    r.offset = 0;
    r.target = ne::InternalRef{1, 0};
    Bytes blob(4, 0); // offset 0 holds 0: a place that points at itself
    const std::vector<ne::Relocation> relocs{r};
    const std::vector<RelocationPlace> out = places(relocs, blob);
    CB_CHECK_EQ(out.size(), 0x10000u); // the chain is cut at 64 Ki hops, as a damaged file must not hang the tool
});

// ---- no data -----------------------------------------------------------------------------------------------------

CB_TEST("decompile.data.data16_without_an_automatic_data_segment", [] {
    // a PE-like module has none: charmap's second segment is data; here use a module whose autodata is 0 by clearing it
    // in a copy of the file
    Bytes file = fs::read_file(testing::data_path("formats/testdata/lzexpand.dll"));
    const ne::Module original = ne::Module::open(file);
    // the NE header's automatic data segment word is at 0x0E of the header
    file[original.ne_offset() + 0x0E] = 0;
    file[original.ne_offset() + 0x0F] = 0;
    const ne::Module m = ne::Module::open(file);
    CB_CHECK_EQ(m.header().autodata_segment, 0);
    const Data d = data16(m, Names16{});
    CB_CHECK_EQ(d.source,
                std::format("/* {} has no automatic data segment. */\nchar codebreaker_data = 1;\n", m.module_name()));
    CB_CHECK_EQ(d.pointers, 0u);
});

// TAPI's data holds the address of KERNEL.621, whose offset is all its code uses: the header declares it as a byte, and the data takes its address.
CB_TEST("decompile.data.data16_takes_the_address_of_an_import_that_is_a_value", [] {
    Bytes file = fs::read_file(testing::data_path("formats/testdata/lzexpand.dll"));
    const ne::Module whole = ne::Module::open(file);
    const ne::Segment data = whole.segments().back();
    CB_CHECK(data.is_data() && data.length > 0x40);
    // the bytes behind the segment are its relocations: one, a far pointer at 20h to the first module's 621
    const std::size_t entry = whole.ne_offset() + (file[whole.ne_offset() + 0x22] | file[whole.ne_offset() + 0x23] << 8) + 8 * (whole.segments().size() - 1);
    file[entry + 5] |= 0x01;
    file.resize(std::max(file.size(), static_cast<std::size_t>(data.file_offset) + data.length + 10));
    const std::uint8_t relocation[] = {0x01, 0x00, 0x03, 0x01, 0x20, 0x00, 0x01, 0x00, 0x6D, 0x02};
    std::copy(std::begin(relocation), std::end(relocation), file.begin() + data.file_offset + data.length);
    file[data.file_offset + 0x20] = file[data.file_offset + 0x21] = 0xFF;   // (the chain ends)
    const ne::Module m = ne::Module::open(file);
    const std::string symbol = m.module_refs().front() + "_621";
    Names16 names;
    const Data called = data16(m, names);
    CB_CHECK(called.source.find("(void __far *)" + symbol) != std::string::npos && called.source.find(symbol + "();") != std::string::npos);
    names.values.insert(symbol);
    const Data value = data16(m, names);
    CB_CHECK(value.source.find("(void __far *)&" + symbol) != std::string::npos && value.source.find(symbol + "();") == std::string::npos);
});

// ENABLE3's data segment is all zeros the file does not hold: they are the data, and no array of none stands before them.
CB_TEST("decompile.data.data16_of_a_segment_the_file_holds_nothing_of", [] {
    Bytes file = fs::read_file(testing::data_path("formats/testdata/lzexpand.dll"));
    const ne::Module whole = ne::Module::open(file);
    const std::size_t entry = whole.ne_offset() + (file[whole.ne_offset() + 0x22] | file[whole.ne_offset() + 0x23] << 8) + 8 * (whole.segments().size() - 1);
    file[entry] = file[entry + 1] = 0;                               // (no place in the file)
    file[entry + 2] = file[entry + 3] = 0;
    file[entry + 5] = static_cast<std::uint8_t>(file[entry + 5] & ~0x01);
    file[entry + 6] = 0x24;
    file[entry + 7] = 0;
    const Data d = data16(ne::Module::open(file), Names16{});
    CB_CHECK(d.source.find("BYTE codebreaker_data[0x24];") != std::string::npos && d.source.find("[0x0]") == std::string::npos);
});

// ---- a table of near code pointers --------------------------------------------------------------------------------

CB_TEST("decompile.data.data16_names_the_functions_of_a_near_table", [] {
    // three words in a row of the data are where functions of segment 1 start, in a segment that calls through a word: no relocation says so (SETUPX's
    // tables of handlers, DS:06CC and DS:0776)
    Bytes file = fs::read_file(testing::data_path("formats/testdata/lzexpand.dll"));
    const ne::Module whole = ne::Module::open(file);
    const ne::Segment code = whole.segments().front(), data = whole.segments().back();
    CB_CHECK(!code.is_data() && data.is_data() && data.length > 0x40);
    const std::uint8_t call[] = {0xFF, 0x16, 0x20, 0x00};   // call word ptr [20h]
    std::copy(std::begin(call), std::end(call), file.begin() + code.file_offset);
    const std::uint32_t starts[] = {0x12, 0x34, 0x56};
    for (std::size_t k = 0; k < 3; ++k) {
        file[data.file_offset + 0x20 + 2 * k] = static_cast<std::uint8_t>(starts[k]);
        file[data.file_offset + 0x21 + 2 * k] = 0;
    }
    const ne::Module m = ne::Module::open(file);
    std::set<core16::SegOff> at;
    for (const std::uint32_t off : starts) at.insert({code.index, off});
    const cb::decompile::describe::NearCodeTables found = cb::decompile::describe::near_code_tables(m, at);
    CB_CHECK_EQ(found.sites.size(), 3u);
    CB_CHECK(found.unsure.empty());
    CB_CHECK(found.sites.contains(0x22) && found.sites.at(0x22) == (core16::SegOff{code.index, 0x34}));
    Names16 names;
    names.function_at = [&](Address16 a) -> std::optional<std::string> {
        return a.segment == code.index ? std::optional<std::string>(std::format("sub_1_{:04X}", a.offset)) : std::nullopt;
    };
    for (const auto& [site, place] : found.sites) names.near_functions[site] = {static_cast<std::uint16_t>(place.seg), static_cast<std::uint16_t>(place.off)};
    const Data d = data16(m, names);
    CB_CHECK(d.source.find("(uint2)sub_1_0012") != std::string::npos && d.source.find("(uint2)sub_1_0056") != std::string::npos);
    // two in a row are chance, unless the code takes where they begin
    at.erase({code.index, 0x56});
    CB_CHECK(cb::decompile::describe::near_code_tables(m, at).sites.empty());
});

// A routine given by its offset as a number, that nothing else reaches (GDI's 1:973A); not one that is called as well, nor a number that is no function's.
CB_TEST("decompile.data.functions_named_by_number", [] {
    Bytes file = fs::read_file(testing::data_path("formats/testdata/lzexpand.dll"));
    const ne::Segment code = ne::Module::open(file).segments().front();
    const std::uint32_t start = code.length - 0x30;
    const auto low = [](std::uint32_t v) { return static_cast<std::uint8_t>(v); };
    const auto high = [](std::uint32_t v) { return static_cast<std::uint8_t>(v >> 8); };
    const std::uint32_t f = start + 0x10, g = start + 0x18;
    const auto found = [&](bool called) {
        const Bytes text = {0x68, low(f), high(f), 0xBA, low(g), high(g), 0x68, 0x11, 0x11,   // push f / mov dx, g / push 1111h
                            static_cast<std::uint8_t>(called ? 0xE8 : 0xB8), 0x0C, 0x00, 0xC3, 0x90, 0x90, 0x90,   // call g / ret
                            0x33, 0xC0, 0xC3, 0x90, 0x90, 0x90, 0x90, 0x90, 0x33, 0xC0, 0xC3};
        std::copy(text.begin(), text.end(), file.begin() + code.file_offset + start);
        const ne::Module m = ne::Module::open(file);
        return cb::decompile::describe::named_by_number(m, {{code.index, start}, {code.index, f}, {code.index, g}});
    };
    CB_CHECK(found(false) == (std::set<core16::SegOff>{{code.index, f}, {code.index, g}}));
    CB_CHECK(found(true) == (std::set<core16::SegOff>{{code.index, f}}));
});

// One whose number stands each time beside its own segment's selector, as the halves of a far pointer, is named there: it is not kept for the number. One use of
// the number alone is enough to keep it.
CB_TEST("decompile.data.functions_named_by_number_beside_their_selector", [] {
    const Bytes original = fs::read_file(testing::data_path("formats/testdata/lzexpand.dll"));
    const ne::Segment code = ne::Module::open(original).segments().front();
    const std::uint32_t start = code.length - 0x30, f = start + 0x20;
    const auto low = [](std::uint32_t v) { return static_cast<std::uint8_t>(v); };
    const auto high = [](std::uint32_t v) { return static_cast<std::uint8_t>(v >> 8); };
    const std::uint8_t l = low(f), h = high(f);
    // whether f is kept for its number, by `text` with a fix-up of the selector of `segment` at `selector`
    const auto kept = [&](Bytes text, std::uint32_t selector, std::uint32_t segment) {
        Bytes file = original;
        text.resize(0x20, 0x90);
        text.insert(text.end(), {0x33, 0xC0, 0xC3});
        std::copy(text.begin(), text.end(), file.begin() + code.file_offset + start);
        const Bytes fixup = {2, 0, low(start + selector), high(start + selector), low(segment), 0, 0, 0};
        std::copy(fixup.begin(), fixup.end(), file.begin() + code.file_offset + code.length + 2);
        const std::set<core16::SegOff> found = cb::decompile::describe::named_by_number(ne::Module::open(file), {{code.index, start}, {code.index, f}});
        return found.contains(core16::SegOff{code.index, f});
    };
    const std::uint32_t own = code.index, other = own + 1;
    CB_CHECK(!kept({0x68, 0xFF, 0xFF, 0x68, l, h, 0xC3}, 1, own));                                    // push seg / push f (TAPI's 14:0B52)
    CB_CHECK(!kept({0xC7, 0x46, 0xE2, l, h, 0xC7, 0x46, 0xE4, 0xFF, 0xFF, 0xC3}, 8, own));            // mov [bp-1Eh], f / mov [bp-1Ch], seg (its 9:083D)
    CB_CHECK(!kept({0xC7, 0x46, 0xE4, 0xFF, 0xFF, 0xC7, 0x46, 0xE2, l, h, 0xC3}, 3, own));            // the selector stored first
    CB_CHECK(kept({0x68, 0xFF, 0xFF, 0x68, l, h, 0xC3}, 1, other));                                   // another segment's selector
    CB_CHECK(kept({0x68, l, h, 0x68, 0xFF, 0xFF, 0xC3}, 4, own));                                     // push f / push seg: two arguments
    CB_CHECK(kept({0xC7, 0x46, 0xE2, l, h, 0xC7, 0x46, 0xE8, 0xFF, 0xFF, 0xC3}, 8, own));             // words that are not side by side
    CB_CHECK(kept({0x68, 0xFF, 0xFF, 0x90, 0x68, l, h, 0xC3}, 1, own));                               // not one right after the other
    CB_CHECK(kept({0x68, 0xFF, 0xFF, 0x68, l, h, 0x68, l, h, 0xC3}, 1, own));                         // a far pointer, and the number alone
    // GDI's 1:971D (push 973Ah / push 4F47h / push 0 / push bp / call near) and MNMSHCO_'s 3:5DD7 (mov [bp-6], 4DD4h / jmp), with a selector elsewhere
    CB_CHECK(kept({0x68, l, h, 0x68, 0x47, 0x4F, 0x6A, 0x00, 0x55, 0xE8, 0x04, 0x00, 0x68, 0xFF, 0xFF, 0xC3, 0xC3}, 13, own));
    CB_CHECK(kept({0xC7, 0x46, 0xFA, l, h, 0xEB, 0x00, 0x68, 0xFF, 0xFF, 0xC3}, 8, own));
});

// A function of another segment named by an offset beside that segment's selector: DEFRAG's sub_3_48DE, `mov ax, 6642h / mov dx, seg 1`.
CB_TEST("decompile.data.functions_named_by_halves", [] {
    Bytes file = fs::read_file(testing::data_path("formats/testdata/lzexpand.dll"));
    const ne::Segment code = ne::Module::open(file).segments().front();
    const std::uint32_t start = code.length - 0x10;
    const auto low = [](std::uint32_t v) { return static_cast<std::uint8_t>(v); };
    const auto high = [](std::uint32_t v) { return static_cast<std::uint8_t>(v >> 8); };
    const Bytes text = {0xB8, 0x20, 0x01, 0xBA, 0xFF, 0xFF, 0xC3, 0x90};   // mov ax, 120h / mov dx, <segment 4> / ret
    std::copy(text.begin(), text.end(), file.begin() + code.file_offset + start);
    // the segment's first fix-up, made one of the selector alone
    const Bytes fixup = {2, 0, low(start + 4), high(start + 4), 4, 0, 0, 0};
    std::copy(fixup.begin(), fixup.end(), file.begin() + code.file_offset + code.length + 2);
    const ne::Module m = ne::Module::open(file);
    const core16::SegOff by{code.index, start}, named{4, 0x120};
    CB_CHECK(cb::decompile::describe::named_by_halves(m, {by, named}) == (std::map<core16::SegOff, std::set<core16::SegOff>>{{by, {named}}}));
    CB_CHECK(cb::decompile::describe::named_by_halves(m, {by, {4, 0x121}, {code.index, 0x120}}).empty());   // no function there; that offset of another segment
});

// The rows of the table a module exports as __GP: a selector, where a fault may come and where it goes on (USER's at 1:0F52).
CB_TEST("decompile.data.fault_ranges_of_the_exported_table", [] {
    Bytes file = fs::read_file(testing::data_path("formats/testdata/lzexpand.dll"));
    const ne::Module before = ne::Module::open(file);
    CB_CHECK(cb::decompile::describe::fault_ranges(before).empty());
    const auto put = [&](std::size_t at, std::uint32_t v) {
        file[at] = static_cast<std::uint8_t>(v);
        file[at + 1] = static_cast<std::uint8_t>(v >> 8);
    };
    const std::string name = "___EXPORTEDSTUB";
    const auto at = std::search(file.begin(), file.end(), name.begin(), name.end());
    CB_CHECK(at != file.end());
    if (at == file.end()) return;
    const std::size_t place = static_cast<std::size_t>(at - file.begin());
    const std::uint32_t ordinal = file[place + name.size()] | file[place + name.size() + 1] << 8;
    std::uint32_t segment = 0, offset = 0;
    for (const ne::Entry& e : before.entries())
        if (e.ordinal == ordinal) segment = e.segment, offset = e.offset;
    for (const ne::Segment& s : before.segments()) {
        if (s.index != segment) continue;
        CB_CHECK(!before.relocations(s).empty());
        const std::size_t record = s.file_offset + s.length + 2, row = s.file_offset + offset;
        file[record] = 2, file[record + 1] = 0;   // (its first fix-up: the selector of segment 1, in the row)
        put(record + 2, offset), put(record + 4, 1), put(record + 6, 0);
        put(row, 0xFFFF), put(row + 2, 0x10), put(row + 4, 0x18), put(row + 6, 0x20), put(row + 8, 0);
    }
    // the name in the table made two: __GP, and one of what is left
    file[place - 1] = 4;
    const std::string shorter = "__GP";
    std::copy(shorter.begin(), shorter.end(), file.begin() + static_cast<std::ptrdiff_t>(place));
    put(place + 4, ordinal);
    file[place + 6] = static_cast<std::uint8_t>(name.size() - 7);
    using Ranges = std::vector<cb::decompile::describe::FaultRange>;
    CB_CHECK(cb::decompile::describe::fault_ranges(ne::Module::open(file)) == (Ranges{{1, 0x10, 0x18, 0x20}}));
});

// ---- cut-off modules ---------------------------------------------------------------------------------------------

CB_TEST("decompile.data.data32_of_a_module_cut_in_its_data", [] {
    // the file ends inside .data
    const Bytes file = fs::read_file(testing::data_path("formats/testdata/lz32.dll"));
    const pe::Image whole = pe::Image::parse(file);
    std::uint32_t raw_ptr = 0;
    for (const pe::Section& s : whole.sections()) {
        if (s.name == ".data")
            raw_ptr = s.raw_ptr;
    }
    const Bytes cut(file.begin(), file.begin() + raw_ptr + 0x60);
    const pe::Image img = pe::Image::parse(cut);
    // the relocation table is gone with the rest of the file: the loader's reader says so (nothing is guessed)
    CB_CHECK_THROWS_AS(FormatError, (void)data32(img, "lz32.dll", functions_in_text(img)));
});

CB_TEST("decompile.data.data16_of_a_module_cut_in_its_data", [] {
    Bytes file = fs::read_file(testing::data_path("formats/testdata/lzexpand.dll"));
    const ne::Module whole = ne::Module::open(file);
    // cut the file in the middle of the automatic data segment (the last segment)
    const ne::Segment last = whole.segments().back();
    file.resize(last.file_offset + 100);
    const ne::Module m = ne::Module::open(file);
    const Data d = data16(m, names_of(m));
    CB_CHECK_EQ(d.size, 644u); // the segment keeps its size; what the file lacks is zeros
    CB_CHECK(d.source.find("(0x64 of them in the file)") != std::string::npos);
});
