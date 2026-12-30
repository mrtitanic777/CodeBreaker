// Listings of an object file (build/front/listing.hpp) and of the source (source_listing.hpp), and the instructions they are read from.
#include <initializer_list>
#include <string>
#include <vector>

#include "build/front/command_line.hpp"
#include "build/front/instruction_reader.hpp"
#include "build/front/listing.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

// The name and the operands' kinds, as "mov r m[esp+8]".
std::string read(std::vector<std::uint8_t> bytes, bool is_32) {
    const Instruction i = read_instruction(bytes, 0, is_32, true);
    if (i.length != static_cast<int>(bytes.size())) return "length " + std::to_string(i.length);
    std::string s;
    for (const std::string_view p : i.prefixes) (s += p) += ' ';
    s += i.name;
    for (const Instruction::Operand& o : i.operands) {
        using Kind = Instruction::Operand::Kind;
        s += ' ';
        if (o.kind == Kind::Register) s += o.name;
        else if (o.kind == Kind::Memory) s += std::to_string(o.size) + "[" + std::string(o.base) + "," + std::string(o.index) + "*" + std::to_string(o.scale) + "," + std::to_string(o.number) + "]";
        else s += std::to_string(o.number);
    }
    return s;
}

// int f(int a) { while (a > 9) a = g(a); return a; }, in a section of its own.
ObjectFile module(bool is_32) {
    ObjectFile f;
    f.source = "a.c";
    f.is_32 = is_32;
    ObjectFile::Section code;
    code.name = is_32 ? ".text" : "_TEXT";
    code.class_name = "CODE";
    code.kind = ObjectFile::Section::Kind::Code;
    code.is_common = is_32;
    using Kind = ObjectFile::Reference::Kind;
    if (is_32) {
        code.bytes = {0x8B, 0x44, 0x24, 0x04, 0x83, 0xF8, 0x0A, 0x7C, 0x0B, 0x50, 0xE8, 0, 0, 0, 0, 0x83, 0xC4, 0x04, 0xEB, 0xF0, 0xC3};
        code.references = {{11, Kind::Relative32, 1, -1}};
    } else {
        code.bytes = {0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x04, 0x3D, 0x0A, 0x00, 0x7C, 0x09, 0x50, 0xE8, 0, 0, 0x83, 0xC4, 0x02, 0xEB, 0xF2, 0x5D, 0xC3};
        code.references = {{13, Kind::Relative16, 1, -1}};
    }
    f.sections = {code};
    ObjectFile::Symbol own, other;
    own.name = "_f";
    own.kind = ObjectFile::Symbol::Kind::Defined;
    own.section = 0;
    own.is_function = other.is_function = true;
    other.name = "_g";
    f.symbols = {own, other};
    return f;
}
ListingNotes notes(const ObjectFile& f) {
    ListingNotes n;
    n.files = {"a.c"};
    ListingNotes::Function one;
    one.name = "f";
    one.size = f.sections[0].size();
    one.body = f.is_32 ? 0 : 3;
    one.has_frame = !f.is_32;
    one.variables = {{"a", false, f.is_32 ? 8 : 4, static_cast<std::uint32_t>(f.is_32 ? 4 : 2)}};
    one.lines = {{0, 2, 0}};
    n.functions = {one};
    return n;
}
std::string from(const std::string& all, std::string_view start) { return all.substr(std::min(all.find(start), all.size())); }

}  // namespace

CB_TEST("front_listing.instructions", [] {
    CB_CHECK_EQ(read({0x8B, 0x44, 0x24, 0x08}, true), "mov eax 4[esp,*1,8]");
    CB_CHECK_EQ(read({0x8D, 0x84, 0x91, 0x10, 0, 0, 0}, true), "lea eax 4[ecx,edx*4,16]");
    CB_CHECK_EQ(read({0x66, 0xC7, 0x45, 0xFE, 0xFF, 0xFF}, true), "mov 2[ebp,*1,-2] -1");
    CB_CHECK_EQ(read({0xF3, 0xA5}, true), "rep movsd");
    CB_CHECK_EQ(read({0xF3, 0xA6}, false), "repz cmpsb");
    CB_CHECK_EQ(read({0x8B, 0x40, 0x06}, false), "mov ax 2[bx,si*1,6]");
    CB_CHECK_EQ(read({0xEB, 0x02}, false), "jmp 4");
    CB_CHECK_EQ(read({0x9B, 0xDD, 0x46, 0x06}, false), "fld 8[bp,*1,6]");
    CB_CHECK_EQ(read({0xDE, 0xE9}, true), "fsubp ST(1) ST(0)");
    CB_CHECK_EQ(read({0x0F, 0xFF}, true), "length 0");
    CB_CHECK_EQ(read({0x8B}, true), "length 0");
});

CB_TEST("front_listing.of_32_bits", [] {
    const ObjectFile f = module(true);
    const ListingNotes n = notes(f);
    const ListedModule m(f, n, true);
    const std::string all = listing_of_32(m, {"a.c", {}, 3, {}, {}});
    CB_CHECK(all.starts_with("\tTITLE\ta.c\n\t.386P\ninclude listing.inc\n"));
    CB_CHECK_EQ(from(all, "PUBLIC\t"), "PUBLIC\t_f\n;\tCOMDAT _f\n_TEXT\tSEGMENT\n; File a.c\n_a$ = 8\n_f\tPROC NEAR\t\t\t\t\t; COMDAT\n; Line 2\n\tmov\teax, DWORD PTR _a$[esp-4]\n$L1:\n"
                "\tcmp\teax, 10\t\t\t\t\t; 0000000aH\n\tjl\tSHORT $L2\n\tpush\teax\n\tcall\t_g\n\tadd\tesp, 4\n\tjmp\tSHORT $L1\n$L2:\n\tret\t0\n_f\tENDP\n_TEXT\tENDS\nEND\n");
    ListingText with_all{"a.c", {true, true}, 3, {}, [](const std::string&) { return std::optional<std::string>("int g();\r\nint f(int a) {}\r\n"); }};
    const std::string cod = listing_of_32(m, with_all);
    CB_CHECK(cod.find("\n; 2    : int f(int a) {}\n\n  00000\t8b 44 24 04\tmov\teax, DWORD PTR _a$[esp-4]\n") != std::string::npos);
    CB_CHECK(cod.find("  0000a\te8 00 00 00 00\tcall\t_g\n") != std::string::npos);
});

CB_TEST("front_listing.of_16_bits", [] {
    const ObjectFile f = module(false);
    const ListingNotes n = notes(f);
    const ListedModule m(f, n, false);
    const std::string all = listing_of_16(m, {"a.c", {}, 2, {"SLIBCE"}, {}});
    CB_CHECK(all.starts_with("\tTITLE   a.c\n\t.286p\n\t.287\nINCLUDELIB      SLIBCE\n"));
    CB_CHECK_EQ(from(all, "\tPUBLIC"), "\tPUBLIC\t_f\n_f\tPROC NEAR\n; Line 2\n\tpush\tbp\n\tmov\tbp,sp\n;\ta = 4\n\tmov\tax,WORD PTR [bp+4]\t;a\n$L1:\n\tcmp\tax,10\t;000aH\n\tjl\t$L2\n\tpush\tax\n\tcall\t_g\n"
                "\tadd\tsp,2\n\tjmp\tSHORT $L1\n$L2:\n\tpop\tbp\n\tret\t\n\n_f\tENDP\n_TEXT      ENDS\nEND\n");
    CB_CHECK(listing_of_16(m, {"a.c", {true, false}, 2, {}, {}}).find("\t*** 000001\t8b ec \t\t\tmov\tbp,sp\n") != std::string::npos);
});

CB_TEST("front_listing.names_of_cplusplus", [] {
    CB_CHECK_EQ(readable_name("?f@B@@QAEXXZ"), "B::f");
    CB_CHECK_EQ(readable_name("??1B@N@@UAE@XZ"), "N::B::~B");
    CB_CHECK_EQ(readable_name("??_7B@@6B@"), "B::`vftable'");
    CB_CHECK_EQ(readable_name("??2@YAPAXI@Z"), "operator new");
    CB_CHECK_EQ(readable_name("_f"), "");
});

CB_TEST("front_listing.switches", [] {
    const auto file = [](const std::vector<std::string>& arguments, Machine machine) {
        const CommandLine c = CommandLine::parse(arguments, machine, [](const std::string&) { return std::optional<std::string>(); });
        std::string s = !c.code_listing ? "none" : c.code_listing_of(c.sources.at(0)) + (c.code_listing->form.with_bytes ? " bytes" : "") + (c.code_listing->form.with_source ? " source" : "");
        for (const std::string& w : c.said) s += "\n" + w;
        return s;
    };
    CB_CHECK_EQ(file({"/c", "/Fa", "a.c"}, Machine::Bits32), "a.asm");
    CB_CHECK_EQ(file({"/c", "/FAcs", "/Faq", "a.c"}, Machine::Bits32), "q.cod bytes source");
    CB_CHECK_EQ(file({"/c", "/Flsub\\", "a.c"}, Machine::Bits32), "sub\\a.cod bytes");
    CB_CHECK_EQ(file({"/c", "/Fa", "/Fc", "a.c"}, Machine::Bits32), "a.cod bytes source\nCommand line warning D4025 : overriding '/Fa' with '/Fc'");
    CB_CHECK_EQ(file({"/c", "/Fcx.y", "/Fa", "a.c"}, Machine::Bits16), "x.y bytes source\nCommand line warning D4001 : listing overrides assembly output");
});
