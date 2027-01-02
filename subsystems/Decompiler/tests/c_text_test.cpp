// Tests of decompile/c_text.hpp. The module's own work -- the decisions it makes over a whole module -- is tested with stand-ins for what
// it asks of the rest (the decompiler, the symbol tables, the L2 library) that answer what the original was given: a 32-bit module with
// its globals, structure, imports and a function that takes its argument in ECX; a PowerPC image; and a real 16-bit module (LZEXPAND.DLL,
// described by the real describer) made compilable with every function "decompiled" by a stand-in.
//
// Notes (an old harness compared the whole text of 19 modules, which needs the native decompiler):
//  - the environment switches CB_SELECTOR_STRUCTS, CB_CODE_DATA and CB_PROTOTYPES are the fields of Policy;
//  - compilable16's result is not kept in the build cache, and `generation()` is the decompiler's own (nothing here is cached);
//  - a function whose own selector structure has overlapping fields is left without a declaration;
//  - a flag the back end reports that the module has no place for is an InternalError;
//  - sizes, addresses and offsets are fixed-width integers, and an address past what the 16-bit layout holds is not carried as a bignum.
#include "decompile/c_text.hpp"
#include "decompile/c_text_internal.hpp"
#include "l2/backends/c/ctree.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <nlohmann/json.hpp>

#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "l2/l2.hpp"

namespace ct = cb::decompile::c_text;
namespace dsc = cb::decompile::describe;
namespace nl = cb::translate::native_l2;
using cb::Json;
using std::string;

namespace {

bool has(const string& text, const string& part) { return text.find(part) != string::npos; }

// ---- a stand-in for the L2 core library --------------------------------------------------------------------------------------

// What the library says of the function documents of these tests: the names each document uses, what it calls ...; the module
// planners plan nothing, each function's declaration is `name(void);`, a selector's structure is its fields one to a line (none
// when they overlap).
struct Typed final : nl::StandIn {
    nl::ModuleNames module_names32(const Json& doc) const override {
        const string function = doc.value("name", "");
        nl::ModuleNames n;
        if (function == "ppc_main") {
            n.calls = {"import1_ord_5"};
            n.arity = {{"import1_ord_5", 2}};
        } else if (function == "sub_401000") {
            n.names = {"uRam00403000", "uRam00403004", "_uRam00403004", "pcRam00403010", "cRam00403020"};
            n.calls = {"MessageBoxA", "__3_YAXPAX_Z", "sub_401000"};
            n.called_through = {"cRam00403020"};
        } else if (function.starts_with("bytes_")) {
            n.names = {"cRam00403040", "_cRam00403040", "bRam00403041", "uRam00403042", "cRam00403044", "iRam00403048"};
        } else if (function.starts_with("points_")) {
            n.names = {"pxRam00403030"};
        } else {
            n.names = {"uRam00403000", "func_0x00010100"};
        }
        return n;
    }
    string signature(const Json&) const override { return "int4 __stdcall f(void)"; }
    std::optional<std::int64_t> takes32(std::string_view) const override { return std::nullopt; }
    std::set<string> type_names(const Json&) const override { return {"unkint5", "uint6", "int4"}; }
    std::vector<string> parameter_names(const Json&) const override { return {}; }
    std::vector<nl::StructAccess> struct_accesses(const Json&, std::string_view) const override { return {}; }
    std::set<string> flags(const Json&, const cb::translate::ctree::Given*) const override { return {}; }
    cb::OrderedMap<string, string> prototypes(const std::vector<std::pair<string, const cb::translate::ctree::HeadingFacts*>>& headings) const override {
        cb::OrderedMap<string, string> out;
        for (const auto& [name, heading] : headings) out.insert_or_assign(name, name + "(void);");
        return out;
    }
    cb::translate::ctree::Plans segment_plan(const cb::translate::ctree::SegmentPlanInput&) const override { return {}; }
    cb::translate::ctree::Plans caller_frame_plan(const cb::OrderedMap<string, std::optional<string>>&, const cb::OrderedMap<string, bool>&) const override {
        return {};
    }
    std::optional<std::vector<string>> seg_layout(const cb::OrderedMap<std::int64_t, string>& fields) const override {
        std::vector<string> out;
        for (const auto& [offset, type] : fields) {
            if (offset < 0) return std::nullopt;   // (overlapping: no layout)
            out.push_back(type + " f_" + std::to_string(offset) + ";");
        }
        return out;
    }
};

// ---- a stand-in for the decompiler and the symbol tables ----------------------------------------------------------------------

class Stand : public ct::Services {
public:
    Stand() : library_(std::make_shared<Typed>()) {}

    ct::Decompiled decompiled;
    ct::Decompiled16 decompiled16;
    std::map<string, string> dlls;
    std::map<string, std::uint32_t> argument_sizes;
    dsc::PowerPcFacts ppc;
    std::map<string, ct::ModuleFacts> seen;   // what each function was written with
    std::mutex seen_mutex;
    std::map<string, string> headings;
    std::map<string, ct::NamesUsed> names16;
    bool all_far = true;

    ct::Decompiled raw(const std::filesystem::path&, std::span<const ct::Va>, const std::filesystem::path&) override { return decompiled; }
    ct::Decompiled16 decompile16(const std::filesystem::path&, const std::optional<std::filesystem::path>&) override { return decompiled16; }
    std::optional<string> c_from_l2(const std::optional<string>& text, ct::FunctionNotes& notes, const std::optional<ct::SegmentImages>&,
                                    ct::ModuleFacts* module) override {
        notes.from_l2 = true;
        const string name = cb::translate::l2::to_json(*notes.l2).value("name", "");
        const std::lock_guard<std::mutex> lock(seen_mutex);   // (the module's functions are written in parallel)
        seen[name] = *module;
        if (module->path == ct::ModuleFacts::Path::Win16) {
            ct::Heading h;
            h.declaration = headings.count(name) ? headings[name] : "int2 " + name + "();";
            h.params = ct::Heading::Params{"int2 " + name, {}};
            module->heading = h;
            if (names16.count(name)) module->names = names16[name];
            return "  int2 " + name + "() { return 0; }  ";
        }
        module->declared = headings.count(name) ? headings[name] : "int4 __stdcall " + name + "(int4 a1)";
        if (name == "sub_401000") module->registers = "ecx";
        if (name == "ppc_main") module->novalue = true;
        return "\n" + (text ? *text : string()) + "\n";
    }
    bool recovers_structures(const dsc::NeDescription&) override { return true; }
    bool tree_images() override { return false; }
    ct::SegmentImages segment_images(const dsc::NeDescription&) override { return {}; }
    const nl::Library& library() override { return library_; }
    std::map<string, string> import_dlls(const std::filesystem::path&) override { return dlls; }
    std::set<ct::Va> callers_of_c_pointers(const std::filesystem::path&) override { return c_callers; }
    std::set<ct::Va> c_callers;
    std::map<ct::Va, std::set<std::int64_t>> fields_of_c_pointers(const std::filesystem::path&) override { return c_fields; }
    std::map<ct::Va, std::set<std::int64_t>> c_fields;
    std::optional<std::uint32_t> argument_bytes(std::string_view, std::string_view name) override {
        const auto it = argument_sizes.find(string(name));
        return it == argument_sizes.end() ? std::nullopt : std::optional<std::uint32_t>(it->second);
    }
    std::optional<std::vector<cb::decompile::struct_text::Structure>> recover_structures(const std::filesystem::path&) override { return std::nullopt; }
    dsc::PowerPcFacts powerpc_facts(const std::filesystem::path&) override { return ppc; }

private:
    nl::Library library_;
};

// A function's L2 document: a MethodDecl of that name (what the stand-in library and decompiler read the name of).
cb::translate::ir::Node* document(cb::Arena& arena, const string& name) { return cb::translate::l2::function_node(arena, {.name = name, .text = "int f(){}"}); }

ct::FunctionNotes notes_of(cb::Arena& arena, const string& name) {
    ct::FunctionNotes n;
    n.l2 = document(arena, name);
    return n;
}

}  // namespace

// ---- the interrupt helpers ------------------------------------------------------------------------------------------------------

CB_TEST("decompile.c_text.interrupt_helper_name", [] {
    const std::vector<string> regs = {"ax", "dx"};
    CB_CHECK_EQ(ct::interrupt_helper_name(0x21, regs), "int21_ax_dx");
    CB_CHECK_EQ(ct::interrupt_helper_name(0x10, {}), "int10_none");
});

CB_TEST("decompile.c_text.interrupt_helpers", [] {
    CB_CHECK(ct::interrupt_helpers({}).empty());
    const ct::Interrupts used = {{0x21, {"ax", "dx"}}, {0x10, {}}};
    const std::vector<string> lines = ct::interrupt_helpers(used);
    const string all = cb::text::join(lines, "\n");
    CB_CHECK(has(all, "struct codebreaker_registers { uint2 ax, bx, cx, dx, si, di, ds, es; uint1 cf, zf; uint2 set; };"));
    CB_CHECK(has(all, "#define int_AX codebreaker_int.ax"));
    CB_CHECK(has(all, "#define int_ZF codebreaker_int.zf"));
    CB_CHECK(has(all, "#define int_BH (*((volatile uint1 *)&codebreaker_int.bx + 1))"));
    CB_CHECK(has(all, "void __far __cdecl codebreaker_int21(volatile struct codebreaker_registers __far *r);   /* INT 21h */"));
    // the registers it sets are the bits of `set`, in the record's order: ax is bit 0, dx bit 3
    CB_CHECK(has(all, "static uint4 codebreaker_int21_ax_dx(volatile struct codebreaker_registers __far *r, uint2 ax, uint2 dx) { r->ax = ax; r->dx = dx; r->set = 0x09; "
                      "codebreaker_int21(r); return (uint4)r->dx << 16 | r->ax; }"));
    CB_CHECK(has(all, "#define int21_ax_dx(ax, dx) codebreaker_int21_ax_dx(codebreaker_int_here, ax, dx)"));
    // (the record is in the function's own frame, reached through SS: nothing of the build's in the module's data segment)
    CB_CHECK(has(all, "#define codebreaker_int_here ((volatile struct codebreaker_registers __far *)(((uint4)codebreaker_ss() << 16) | (uint2)&codebreaker_int))"));
    CB_CHECK(!has(all, "extern struct codebreaker_registers"));
    CB_CHECK(has(all, "#define int10_none() codebreaker_int10_none(codebreaker_int_here)"));
    // sorted: INT 10h before INT 21h
    CB_CHECK(all.find("codebreaker_int10(volatile") < all.find("codebreaker_int21(volatile"));
});

CB_TEST("decompile.c_text.a_function_that_takes_an_interrupt_has_its_registers", [] {
    CB_CHECK_EQ(ct::with_interrupt_local("int f(a1)\nint a1;\n{\n  int x;\n  int21_ax(a1);\n  return int_BX;\n}"),
                "int f(a1)\nint a1;\n{\n  volatile struct codebreaker_registers codebreaker_int;\n  int x;\n  int21_ax(a1);\n  return int_BX;\n}");
    CB_CHECK_EQ(ct::with_interrupt_local("int f()\n{\n  return print_AX;\n}"), "int f()\n{\n  return print_AX;\n}");
});

CB_TEST("decompile.c_text.a_functions_first_byte_is_read_as_a_byte", [] {
    std::set<std::string> read;
    const auto is_function = [](std::string_view w) { return w == "stub"; };
    CB_CHECK_EQ(ct::with_function_bytes("  if (stub == (code)0xb8) {\n  if (other != (code)0x0) {", is_function, read),
                "  if (*(uint1 __far *)stub == 0xb8) {\n  if (other != (code)0x0) {");
    CB_CHECK(read == std::set<std::string>{"stub"});
});

CB_TEST("decompile.c_text.the_upper_bytes_of_a_parameter_are_a_local", [] {
    CB_CHECK_EQ(ct::with_split_parameters("int2 f(a3)\nint2 a3;\n{\n  xunknown4 x;\n  stack0x0007 = SUB43(x,1);\n  x = CONCAT31(stack0x0007,1);\n}"),
                "int2 f(a3)\nint2 a3;\n{\n  uint4 param_bytes_7;\n  xunknown4 x;\n  param_bytes_7 = SUB43(x,1);\n  x = CONCAT31(param_bytes_7,1);\n}");
    const std::string read_first = "int2 f(a3)\nint2 a3;\n{\n  x = stack0x0007;\n  stack0x0007 = 1;\n}";
    CB_CHECK_EQ(ct::with_split_parameters(read_first), read_first);

    // a text of another data segment, by its name: in a far pointer, and as two words
    const std::string_view kept("ab\0\0%d\n\0\x01z\0", 11);
    const cb::Bytes segment(kept.begin(), kept.end());
    const std::map<std::int64_t, cb::ByteView> segments{{5, segment}};
    std::set<std::pair<std::int64_t, std::int64_t>> named;
    const std::string sel = "((uint2)((uint4)(void __far *)codebreaker_segment_5 >> 16))", other = "((uint2)((uint4)(void __far *)codebreaker_segment_6 >> 16))";
    CB_CHECK_EQ(ct::with_named_texts("f(1,MK_FP(" + sel + ",4),0," + sel + ",g(0x4," + sel + "),CONCAT22(" + sel + ",0x0003));", segments, named),
                "f(1,MK_FP(" + sel + ",text_5_0004),text_5_0000," + sel + ",g(text_5_0004," + sel + "),CONCAT22(" + sel + ",text_5_0003));");
    CB_CHECK((named == std::set<std::pair<std::int64_t, std::int64_t>>{{5, 0}, {5, 3}, {5, 4}}));
    // (inside a text, at what is none, a variable, another segment: as they are)
    const std::string left = "f(1," + sel + ",5," + sel + ",8," + sel + ",x4," + sel + ",4," + other + ",(char *)0x4," + sel + ",MK_FP(" + sel + ",x + 4));";
    CB_CHECK_EQ(ct::with_named_texts(left, segments, named), left);
    CB_CHECK_EQ(ct::text_of_segment(segment, 4).value_or(""), "%d\n");
});

CB_TEST("decompile.c_text.a_word_of_a_long_is_used_as_a_word", [] {
    const auto narrower = [](std::string_view prefix, std::uint32_t address) -> std::optional<string> {
        if (address != 0x101803dc) return std::nullopt;
        return string(prefix == "i" ? "int2" : "uint2") + " *";
    };
    CB_CHECK_EQ(ct::with_narrower_globals("f(3,xRam101803dc,xRam101803de);\n  iRam101803dc = 1;", narrower),
                "f(3,(*(uint2 *)&xRam101803dc),xRam101803de);\n  (*(int2 *)&iRam101803dc) = 1;");
});

CB_TEST("decompile.c_text.interrupt_routines", [] {
    const string r = ct::interrupt_routines({0x21});
    CB_CHECK(has(r, "_codebreaker_int21 proc far"));
    CB_CHECK(has(r, "        int  021h"));
    CB_CHECK(has(r, "        mov  bx, word ptr [bp+2]"));
    CB_CHECK(has(r, "L_21_es:"));
    CB_CHECK(r.ends_with("_TEXT ends\nend\n"));
    CB_CHECK(!has(r, "DGROUP"));
    // (in a segment of the module's, for one that loads itself)
    const string own = ct::interrupt_routines({0x21}, "CODE3", "MCODE");
    CB_CHECK(has(own, "CODE3 segment word public 'MCODE'"));
    CB_CHECK(has(own, "assume cs:CODE3\n"));
    CB_CHECK(own.ends_with("CODE3 ends\nend\n"));
});

// ---- strings and selectors ----------------------------------------------------------------------------------------------------

CB_TEST("decompile.c_text.string_literal", [] {
    const cb::Bytes hello = {'H', 'i', '\n', '"', '?', 0};
    CB_CHECK_EQ(ct::string_literal(hello).value_or("none"), "\"Hi\\n\\\"\\?\"");
    CB_CHECK(!ct::string_literal(cb::Bytes{'a'}));                      // too short
    CB_CHECK(!ct::string_literal(cb::Bytes{'a', 'b'}));                 // not terminated
    CB_CHECK(!ct::string_literal(cb::Bytes{1, 2, 3, 'a', 0}));          // mostly not text
    CB_CHECK(!ct::string_literal(cb::Bytes{'a', 'b', 'c', 0x90, 0}));   // a byte that is not text at all
    CB_CHECK_EQ(ct::string_literal(cb::Bytes{'a', 0, 'b', 0}).value_or("none"), "\"a\\000b\"");
});

CB_TEST("decompile.c_text.shared_selector_structs", [] {
    Stand stand;
    const std::map<string, std::map<string, std::map<std::int64_t, string>>> shared = {
        {"seg_1", {{"f", {{0, "uint2"}}}, {"g", {{2, "uint2"}}}}},      // agree: one for the module
        {"seg_2", {{"f", {{0, "uint2"}}}, {"g", {{0, "uint1"}}}}},      // the offset has two types: each its own
    };
    const ct::SharedSelectorStructs s = ct::shared_selector_structs(stand.library(), shared);
    CB_CHECK_EQ(s.declarations.size(), std::size_t(3));
    CB_CHECK_EQ(s.declarations[0], "typedef _Packed struct seg_1 { uint2 f_0; uint2 f_2; } seg_1;");
    CB_CHECK_EQ(s.declarations[1], "typedef _Packed struct seg_f_2 { uint2 f_0; } seg_f_2;");
    CB_CHECK_EQ(s.declarations[2], "typedef _Packed struct seg_g_2 { uint1 f_0; } seg_g_2;");
    CB_CHECK_EQ(s.renames.at("f").at("seg_2"), "seg_f_2");
    CB_CHECK_EQ(s.renames.at("g").at("seg_2"), "seg_g_2");
    CB_CHECK(!s.renames.contains("f") || !s.renames.at("f").contains("seg_1"));
});

CB_TEST("decompile.c_text.module_facts16_loads_ds_for_data_reached_through_es", [] {
    // push bp / mov bp, sp / push ds / test byte ptr [bp + 6], 8 / mov bx, DGROUP / mov es, bx / and word ptr es:[44h], 0FFFEh / pop ds / pop bp / retf 6
    std::vector<std::uint8_t> code = {0x55, 0x8B, 0xEC, 0x1E, 0xF6, 0x46, 0x06, 0x08, 0xBB, 0x8B, 0x68, 0x8E, 0xC3, 0x26, 0x83, 0x26, 0x44, 0x00, 0xFE, 0x1F, 0x5D, 0xCA, 0x06, 0x00};
    const auto loads = [&](std::optional<std::int64_t> dgroup) {
        return ct::module_facts16(cb::ByteView(code), 0, static_cast<std::int64_t>(code.size()), "far", std::nullopt, dgroup, true, 1).loadds;
    };
    CB_CHECK(loads(0x688B));
    CB_CHECK(!loads(0x688C));   // another segment's number
    code[13] = 0x90;            // the same store through the caller's DS: that one is meant
    CB_CHECK(!loads(0x688B));
});

CB_TEST("decompile.c_text.module_facts16_reads_the_instructions", [] {
    // push bp / mov bp,sp / les bx,[bp+6] / mov ax,es:[bx] / mov [bp-2],ss / ret
    const cb::Bytes code = {0x55, 0x8b, 0xec, 0xc4, 0x5e, 0x06, 0x26, 0x8b, 0x07, 0x8c, 0x56, 0xfe, 0xc3};
    const ct::ModuleFacts f = ct::module_facts16(cb::ByteView(code), 0, 13, "near", std::nullopt, std::nullopt, false, 1);
    CB_CHECK(f.have_code);
    CB_CHECK_EQ(f.selector.value_or(0), cb::core16::kFirstSelector);
    CB_CHECK(f.loads.contains(6));
    CB_CHECK_EQ(f.widths_near.at("a2"), 2);   // (a near function takes its first argument at bp+4: the far pointer at bp+6 is its second, read as a word)
    CB_CHECK_EQ(f.widths_far.at("a1"), 2);    // (a far function takes its first at bp+6)
    CB_CHECK(!f.exported);
    const cb::Bytes exported = {0x8c, 0xd8, 0x90, 0x55};
    CB_CHECK(ct::module_facts16(cb::ByteView(exported), 0, 4, "far", std::nullopt, std::nullopt, false).exported);
    CB_CHECK(!ct::module_facts16(std::nullopt, 0, 4, "far", std::nullopt, std::nullopt, false).have_code);
});

CB_TEST("decompile.c_text.call_counts", [] {
    const std::map<string, std::set<std::int64_t>> calls = {{"a", {2}}, {"b", {1, 2}}, {"c", {3}}};
    const auto counts = ct::call_counts(calls, {"a", "b"});
    CB_CHECK_EQ(counts.size(), std::size_t(1));   // b is called with two different counts; c is not asked for
    CB_CHECK_EQ(counts.at("a"), 2);
});

CB_TEST("decompile.c_text.constants", [] {
    CB_CHECK_EQ(ct::cflags().size(), std::size_t(7));
    CB_CHECK(std::ranges::find(ct::cflags(), "-j") != ct::cflags().end());   // (its C has char for a byte with a sign)
    CB_CHECK(ct::header16().starts_with("typedef long long int8;"));
    CB_CHECK(ct::seg_ptr().starts_with("#define SEG_PTR(T, s)"));
    CB_CHECK_EQ(ct::interrupt_registers().size(), std::size_t(8));
    CB_CHECK_EQ(ct::intrinsics16().size(), std::size_t(21));
    for (const char* word : {"CONCAT24", "CONCAT26", "CONCAT44", "SUB81", "SUB82", "SUB84", "ROUND", "NAN", "ABS", "codebreaker_float4", "codebreaker_bits4", "codebreaker_float8", "codebreaker_bits8"})
        CB_CHECK(has(ct::intrinsics16().at(word), string(word) + "("));   // (OLE2DISP's VarDateFromI2 called CONCAT26, which nothing gave a body)
    CB_CHECK(has(string(ct::header16()), "typedef float float4;"));   // (DIALER's 1:1880 stores a double as one)
    CB_CHECK(has(ct::intrinsics16().at("in"), "0xEC"));
});

// ---- a 32-bit module ------------------------------------------------------------------------------------------------------------

// A global that holds a pointer is declared by what the functions have it point to, not by its name: KERNEL32 stores a byte through one, and four were stored.
CB_TEST("decompile.c_text.a_global_pointer_points_to_what_the_code_uses", [] {
    Stand stand;
    auto arena = std::make_shared<cb::Arena>();
    stand.decompiled.arena = arena;
    std::int64_t at = 0x401000;
    for (const auto& [name, type] : {std::pair<string, string>{"points_a", "xunknown1"}, {"points_b", "xunknown1"}, {"points_c", "xunknown2"}}) {
        stand.decompiled.order.push_back(name);
        stand.decompiled.texts.insert_or_assign(name, "int f(){}");
        stand.decompiled.by_va[at] = name;
        at += 0x100;
        ct::FunctionNotes notes = notes_of(*arena, name);
        notes.l2_exact_json = R"({"node":"MethodDecl","name":")" + name + R"(","body":[{"node":"Unary","op":"*","x":{"node":"Name","type":{"kind":"ptr","space":"flat","to":{"kind":"class","name":")" +
                              type + R"("}},"sym":{"kind":"global","name":"pxRam00403030"}}}]})";
        stand.decompiled.notes[name] = notes;
    }
    const ct::Compilable32 m = ct::compilable32(stand, "demo.dll", {}, "out");
    CB_CHECK(has(m.preamble, "#define pxRam00403030 (*(xunknown1 * *)0x00403030)"));
    CB_CHECK(has(m.preamble, "#define pxRam00403030_xunknown2 (*(xunknown2 * *)0x00403030)"));
    CB_CHECK(stand.seen.at("points_a").aliases.empty());
    CB_CHECK(stand.seen.at("points_c").aliases.at("pxRam00403030") == "pxRam00403030_xunknown2");
});

// A byte that the decompiler names char has a sign, as the C that is compared with it; one it names bool or unsigned has none.
CB_TEST("decompile.c_text.a_global_named_char_has_a_sign", [] {
    Stand stand;
    auto arena = std::make_shared<cb::Arena>();
    stand.decompiled.arena = arena;
    stand.decompiled.order = {"bytes_a", "bytes_b"};
    stand.decompiled.by_va = {{0x401000, "bytes_a"}, {0x401100, "bytes_b"}};
    for (const std::string& name : stand.decompiled.order) {
        stand.decompiled.texts.insert_or_assign(name, "int f(){}");
        ct::FunctionNotes notes = notes_of(*arena, name);
        const std::int64_t width = name == "bytes_a" ? 1 : 4;   // (the place at 403044: a byte in one, four in the other)
        notes.globals = {{0x403040, 1, 0}, {0x403041, 1, 0}, {0x403042, 1, 0}, {0x403044, width, 0}, {0x403048, 1, 0}};
        stand.decompiled.notes[name] = notes;
    }
    const ct::Compilable32 m = ct::compilable32(stand, "demo.dll", {}, "out");
    CB_CHECK(has(m.preamble, "#define cRam00403040 (*(char *)0x00403040)"));
    CB_CHECK(has(m.preamble, "#define _cRam00403040 (*(char *)0x00403040)"));
    CB_CHECK(has(m.preamble, "#define bRam00403041 (*(uint1 *)0x00403041)"));
    CB_CHECK(has(m.preamble, "#define uRam00403042 (*(uint1 *)0x00403042)"));
    CB_CHECK(has(m.preamble, "#define iRam00403048 (*(int1 *)0x00403048)"));
    CB_CHECK(has(m.preamble, "#define cRam00403044 (*(char *)0x00403044)"));
    CB_CHECK(has(m.preamble, "#define cRam00403044_4 (*(uint4 *)0x00403044)"));   // (four bytes under that name stay a number without one)
    CB_CHECK(stand.seen.at("bytes_b").aliases.at("cRam00403044") == "cRam00403044_4");
    CB_CHECK(!stand.seen.at("bytes_a").aliases.contains("cRam00403044"));
});

// The Scheduler of Windows NT 4 writes the digits of a number backwards, from a local into the room below it.
CB_TEST("decompile.c_text.the_whole_frame_of_the_original", [] {
    const auto depth = [](std::initializer_list<std::uint8_t> code) { return ct::frame_depth(cb::Bytes(code)); };
    CB_CHECK_EQ(depth({0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x28, 0x56}), 0x2Cu);
    CB_CHECK_EQ(depth({0x56, 0x57, 0x81, 0xEC, 0x00, 0x02, 0x00, 0x00}), 0x208u);
    CB_CHECK_EQ(depth({0x55, 0x8B, 0xEC, 0xB8, 0x10, 0x20, 0x00, 0x00, 0xE8}), 0x2014u);
    CB_CHECK_EQ(depth({0x55, 0x8B, 0xEC, 0x56}) + depth({0x83, 0xEC}) + depth({}), 0u);

    const std::string tail = " } _f;   /* locals at their offsets in the original's frame */\n  return 0;\n}\n", head = "int4 f(void)\n\n{\n  ";
    CB_CHECK_EQ(ct::with_whole_frame(head + "struct { xunknown2 axStack_1e[3]; int4 iStack_18;" + tail, 0x2C),
                head + "struct { uint1 _below[14]; xunknown2 axStack_1e[3]; int4 iStack_18;" + tail);
    CB_CHECK_EQ(ct::with_whole_frame(head + "volatile struct { s_f * psStack_c; uint1 _rest[8];" + tail, 0x10), head + "volatile struct { uint1 _below[4]; s_f * psStack_c; uint1 _rest[8];" + tail);
    for (const std::string& same : {head + "struct { int4 iStack_2c;" + tail, head + "struct { union { struct { int4 iStack_8; }; };" + tail, head + "return 0;\n}\n"})
        CB_CHECK_EQ(ct::with_whole_frame(same, 0x2C), same);
});

CB_TEST("decompile.c_text.compilable32", [] {
    Stand stand;
    auto arena = std::make_shared<cb::Arena>();
    stand.decompiled.arena = arena;
    stand.decompiled.order = {"sub_401000", "sub_401100"};
    stand.decompiled.texts.insert_or_assign("sub_401000", "int f(){}");
    stand.decompiled.texts.insert_or_assign("sub_401100", "int g(){}");
    stand.decompiled.by_va = {{0x401000, "sub_401000"}, {0x401100, "sub_401100"}};
    ct::FunctionNotes first = notes_of(*arena, "sub_401000");
    first.globals = {{0x403000, 4, 0}, {0x403004, 4, 0}, {0x403010, 4, 0}, {0x403020, 4, 0}};
    first.structs = {{"s_f", 8, {{0, 4, "int4"}, {6, 2, "weird"}}}};
    ct::FunctionNotes second = notes_of(*arena, "sub_401100");
    second.globals = {{0x403000, 1, 0}};   // a function that uses the word at its own width
    stand.decompiled.notes["sub_401000"] = first;
    stand.decompiled.notes["sub_401100"] = second;
    stand.decompiled.numbered["Ordinal_7"] = {"MFC42", 7, std::nullopt};
    stand.dlls = {{"MessageBoxA", "USER32"}, {"__3_YAXPAX_Z", "MSVCRT20"}};
    stand.decompiled.renamed["__3_YAXPAX_Z"] = 0;   // (`??3@YAXPAX@Z`, C++'s delete: no table knows it by the C name)
    stand.argument_sizes = {{"MessageBoxA", 16}};

    stand.headings["sub_401100"] = "int4 __cdecl sub_401100(int4 in_edx,int4 in_esi,int4 a1)";   // (registers no convention names)

    const ct::Compilable32 m = ct::compilable32(stand, "demo.dll", {}, "out");

    CB_CHECK(has(m.preamble, "int4 __cdecl sub_401100();\n#pragma aux sub_401100 \"_*\" parm caller [edx] [esi] value [eax] modify exact [eax ecx edx];"));
    CB_CHECK_EQ(m.order.size(), std::size_t(2));
    CB_CHECK_EQ(m.texts.at("sub_401000"), "int f(){}");   // the back end's text, with the blank lines taken off
    CB_CHECK(m.preamble.starts_with("#pragma pack(1)"));
    // the globals as macros at their addresses, by the width most of the uses give; a pointer to char, a code pointer, the core's other name
    CB_CHECK(has(m.preamble, "#define uRam00403000 (*(uint4 *)0x00403000)"));
    CB_CHECK(has(m.preamble, "#define uRam00403004 (*(uint4 *)0x00403004)"));
    CB_CHECK(has(m.preamble, "#define _uRam00403004 (*(uint4 *)0x00403004)"));
    CB_CHECK(has(m.preamble, "#define pcRam00403010 (*(char * *)0x00403010)"));
    CB_CHECK(has(m.preamble, "#define cRam00403020 (*(code * *)0x00403020)"));   // (called through: it holds a function pointer)
    // sub_401100 reads the word as a byte: its own width, by an alias defined once
    CB_CHECK(has(m.preamble, "#define uRam00403000_1 (*(uint1 *)0x00403000)"));
    CB_CHECK(stand.seen.at("sub_401100").aliases.at("uRam00403000") == "uRam00403000_1");
    CB_CHECK(stand.seen.at("sub_401000").aliases.empty());
    CB_CHECK(stand.seen.at("sub_401000").shared->pointer_globals.contains("pcRam00403010"));
    CB_CHECK(stand.seen.at("sub_401000").shared->pointer_globals.contains("_uRam00403004") == false);
    CB_CHECK(stand.seen.at("sub_401000").shared->called_through.contains("cRam00403020"));
    CB_CHECK(stand.seen.at("sub_401000").without_notes);
    // the declarations: the import (its argument bytes from the table), each function, and the ECX pragma
    CB_CHECK(has(m.preamble, "int __stdcall MessageBoxA();"));
    CB_CHECK(has(m.preamble, "int __cdecl __3_YAXPAX_Z();"));   // (its caller takes the argument off: MFC30 returned to a wrong place, and WordPad crashed)
    CB_CHECK(has(m.preamble, "int4 __stdcall sub_401000(int4 a1);"));
    CB_CHECK(has(m.preamble, "#pragma aux sub_401000 \"_*\" parm routine [ecx] value [eax] modify [eax ecx edx];"));
    CB_CHECK(m.in_ecx.contains("sub_401000") && m.in_edx.empty());
    CB_CHECK(m.imports == (std::vector<string>{"MessageBoxA", "__3_YAXPAX_Z"}));
    // the structure, its filler, and a type the header does not know as the bytes it takes
    CB_CHECK(has(m.preamble, "typedef struct s_f s_f;"));
    CB_CHECK(has(m.preamble, "struct s_f { int4 f_0; uint1 _pad_4[2]; xunknown2 f_6; };"));
    // a method whose result is a float has it in ST0: `value [eax]` is an error (WANGIMG.EXE's sub_00C370, and each function that called it)
    stand.headings["sub_401000"] = "float __stdcall sub_401000(int4 a1)";
    CB_CHECK(has(ct::compilable32(stand, "demo.dll", {}, "out").preamble, "#pragma aux sub_401000 \"_*\" parm routine [ecx] modify [eax ecx edx];"));
    // the core's names for values of sizes C has no type for are given a type each; one already declared is not
    CB_CHECK(has(m.preamble, "typedef long long unkint5;"));
    CB_CHECK(has(m.preamble, "typedef unsigned long long uint6;"));
    CB_CHECK(!has(m.preamble, "typedef int int4;\ntypedef int int4;"));
    CB_CHECK_EQ(m.declarations.at("sub_401000"), "int4 __stdcall sub_401000(int4 a1);");
    CB_CHECK_EQ(m.docs.size(), std::size_t(2));
    CB_CHECK_EQ(m.by_va.at(0x401100), "sub_401100");
});

CB_TEST("decompile.c_text.compilable32_calls_c_functions_through_pointers_as_c_functions", [] {
    Stand stand;
    auto arena = std::make_shared<cb::Arena>();
    stand.decompiled.arena = arena;
    stand.decompiled.order = {"c_caller", "other"};
    const string text = "{\n  (*pcRam00403010)(a1);\n  x = (*(code *)a2->f_4)((*p)(1),2);\n  y = (**(code **)(a1 + 4))();\n  *(int4 *)a1 = (*a3);\n}";
    for (const string name : {"c_caller", "other"}) {
        stand.decompiled.texts.insert_or_assign(name, text);
        stand.decompiled.notes[name] = notes_of(*arena, name);
    }
    stand.decompiled.by_va = {{0x401000, "c_caller"}, {0x401100, "other"}};
    stand.c_callers = {0x401000};
    const ct::Compilable32 m = ct::compilable32(stand, "demo.dll", {}, "out");
    CB_CHECK_EQ(m.texts.at("c_caller"), "{\n  (*(ccode *)pcRam00403010)(a1);\n  x = (*(ccode *)a2->f_4)((*(ccode *)p)(1),2);\n  y = (*(ccode *)*(code **)(a1 + 4))();\n  *(int4 *)a1 = (*a3);\n}");
    CB_CHECK_EQ(m.texts.at("other"), text);
    CB_CHECK(has(m.preamble, "typedef int __cdecl ccode();"));
});

// A function that calls both kinds: those from the fields known to hold C functions are. The arguments of a long call are on the next line. VSMSW and VSDRW of NT 4.
CB_TEST("decompile.c_text.compilable32_calls_c_functions_from_their_fields_in_a_mixed_function", [] {
    Stand stand;
    auto arena = std::make_shared<cb::Arena>();
    stand.decompiled.arena = arena;
    stand.decompiled.order = {"mixed"};
    stand.decompiled.texts.insert_or_assign("mixed", "{\n  (*((struct_1 *)a2)->f_1310)\n            (a1,2);\n  (*getit)(a2);\n  (**(code **)(a2 + 0x1310))(3);\n  (*a2->f_131)(4);\n}");
    stand.decompiled.notes["mixed"] = notes_of(*arena, "mixed");
    stand.decompiled.by_va = {{0x401000, "mixed"}};
    stand.c_fields = {{0x401000, {0x1310}}};
    CB_CHECK_EQ(ct::compilable32(stand, "demo.dll", {}, "out").texts.at("mixed"),
                "{\n  (*(ccode *)((struct_1 *)a2)->f_1310)\n            (a1,2);\n  (*getit)(a2);\n  (*(ccode *)*(code **)(a2 + 0x1310))(3);\n  (*a2->f_131)(4);\n}");
});

CB_TEST("decompile.c_text.compilable32_a_function_the_back_end_declines", [] {
    Stand stand;
    auto arena = std::make_shared<cb::Arena>();
    stand.decompiled.arena = arena;
    stand.decompiled.order = {"lonely"};
    stand.decompiled.texts.insert_or_assign("lonely", "int f(){}");
    stand.decompiled.notes["lonely"] = ct::FunctionNotes();   // no document: the printed text stays, and there is no declaration
    const ct::Compilable32 m = ct::compilable32(stand, "demo.dll", {}, "out");
    CB_CHECK_EQ(m.texts.at("lonely"), "");
    CB_CHECK(m.declarations.empty());
    CB_CHECK(m.docs.empty());
});

CB_TEST("decompile.c_text.compilable32_crt_names_its_own_library_functions", [] {
    // a module that is itself a C runtime defines sqrt: the helpers' prototype of the name steps aside
    Stand stand;
    auto arena = std::make_shared<cb::Arena>();
    stand.decompiled.arena = arena;
    stand.decompiled.order = {"sqrt"};
    stand.decompiled.texts.insert_or_assign("sqrt", "double f(){}");
    stand.decompiled.notes["sqrt"] = notes_of(*arena, "sqrt");
    stand.headings["sqrt"] = "double __stdcall sqrt(double a1)";
    const ct::Compilable32 m = ct::compilable32(stand, "msvcrt.dll", {}, "out");
    CB_CHECK(has(m.preamble, "double __stdcall sqrt(double a1);"));
    CB_CHECK(!has(m.preamble, "double sqrt(double); "));
    CB_CHECK(has(m.preamble, "double sin(double);"));
});

// ---- a PowerPC image ---------------------------------------------------------------------------------------------------------------

CB_TEST("decompile.c_text.compilable_powerpc", [] {
    Stand stand;
    auto arena = std::make_shared<cb::Arena>();
    stand.decompiled.arena = arena;
    stand.decompiled.order = {"ppc_main", "ppc_other"};
    stand.decompiled.texts.insert_or_assign("ppc_main", "int f(){}");
    stand.decompiled.texts.insert_or_assign("ppc_other", "int g(){}");
    stand.decompiled.by_va = {{0x10000, "ppc_main"}, {0x10080, "ppc_other"}};
    ct::FunctionNotes main = notes_of(*arena, "ppc_main");
    main.globals = {{0x400000, 8, 0}};
    stand.decompiled.notes["ppc_main"] = main;
    stand.decompiled.notes["ppc_other"] = notes_of(*arena, "ppc_other");
    stand.ppc.spans = {{0x10000, 0, 0x1000}};
    stand.ppc.imports = {{0x10200, "import1_ord_5"}};
    const ct::ModulePPC m = ct::compilable_powerpc(stand, "demo/DEMO.XEX", "out");
    CB_CHECK_EQ(m.made.name(), "demo.xex");
    CB_CHECK(m.made.header().starts_with("#pragma pack(1)"));
    CB_CHECK(has(m.made.header(), "typedef uint8 code();"));   // (a code pointer is 8 bytes wide here)
    CB_CHECK(has(m.made.header(), "uint8 import1_ord_5();"));
    CB_CHECK(has(m.made.header(), "int4 __stdcall ppc_main();"));
    // `ppc_other`'s names say a place inside the image that is not a function made: it is called where it is, in the original
    CB_CHECK(has(m.made.header(), "#define func_0x00010100 ((code *)0x00010100)"));
    CB_CHECK(m.novalue.contains("ppc_main"));
    CB_CHECK_EQ(m.externs.at("import1_ord_5"), 0x10200);
    CB_CHECK_EQ(m.argc.at("import1_ord_5"), 2);
    CB_CHECK_EQ(m.made.texts().at("ppc_main"), "int f(){}");
    CB_CHECK_EQ(m.made.by_va().at(0x10080), "ppc_other");
});

// ---- a 16-bit module -----------------------------------------------------------------------------------------------------------------

CB_TEST("decompile.c_text.compilable16_on_lzexpand", [] {
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lzexpand.dll");
    cb::fs::ScopedTempDir dir;
    dsc::NoKnowledge knowledge;
    auto description = std::make_shared<dsc::NeDescription>(dsc::describe16(cb::formats::ne::Module::open_file(module), dir.path(), knowledge));
    Stand stand;
    auto arena = std::make_shared<cb::Arena>();
    stand.decompiled16.arena = arena;
    stand.decompiled16.description = description;
    std::vector<string> made_names;
    for (const auto& [va, name] : description->names) {
        if (!description->where_map.contains(va)) continue;
        // the decompiler "makes" every function but one it could not
        if (name == description->names.begin()->second) continue;
        stand.decompiled16.texts.insert_or_assign(name, "int2 " + name + "() { }");
        stand.decompiled16.order.push_back(name);
        stand.decompiled16.by_va[va] = name;
        description->notes[name] = notes_of(*arena, name);
        made_names.push_back(name);
    }
    CB_CHECK(made_names.size() > 5);
    // the first function made calls `in`, takes INT 21h and uses a global of the data segment and the BIOS data
    const string first = made_names.front();
    ct::NamesUsed used;
    used.called = {"in", "GetVersion"};
    used.globals = {{"u", "00000030"},
                    {"i", "00400010"}};
    used.mk_fp = true;
    stand.names16[first] = used;

    const ct::Module16 m = ct::compilable16(stand, module, dir.path(), {});

    CB_CHECK_EQ(m.made.order().size(), made_names.size() + 1);   // the function the decompiler could not make stays, with a body that says so
    CB_CHECK_EQ(m.failed.size(), std::size_t(1));
    CB_CHECK(m.failed.begin()->second == "the decompiler could not make it");
    const string& header = m.made.header();
    CB_CHECK(header.starts_with("typedef long long int8;"));
    for (const string& n : made_names) CB_CHECK(has(header, n + "(void);"));   // each declared with the parameters the library says every call agrees on
    CB_CHECK(has(header, "uint1 in(uint2 port);\n#pragma aux in = 0xEC parm [dx] value [al];"));   // the intrinsic it calls
    // the global in the data segment is an offset through DS, as in the original; the one through selector 0040h is the BIOS data
    CB_CHECK(has(header, "#define uRam00000030 (*(uint2 *)0x30)"));
    CB_CHECK(has(header, "#define iRam00400010 (*(int2 __far *)MK_FP(0x40, 0x10))"));
    CB_CHECK(m.bios_data);
    CB_CHECK(has(header, "#define MK_FP(s, o)"));
    CB_CHECK_EQ(m.declarations.size(), m.made.order().size());
    // a function's facts as it was written: its segment's selector, the model the description gave it
    const ct::ModuleFacts& facts = stand.seen.at(first);
    CB_CHECK(facts.path == ct::ModuleFacts::Path::Win16);
    CB_CHECK(facts.have_code);
    CB_CHECK(facts.without_notes);
    CB_CHECK(facts.selector.has_value());
    // every function of the description has its place
    for (const string& n : made_names) CB_CHECK(m.made.texts().contains(n));
    for (const auto& [va, place] : m.where) CB_CHECK_EQ(place.seg, description->where_map.at(va).seg);
    // no policy switch: the prototypes the library agreed on are not asked for
    ct::Policy off;
    off.prototypes = false;
    const ct::Module16 plain = ct::compilable16(stand, module, dir.path(), off);
    CB_CHECK(plain.prototyped.empty());
    for (const string& n : made_names) CB_CHECK(has(plain.made.header(), "int2 " + n + "();"));   // (else each by its heading)
    CB_CHECK(!m.prototyped.empty());
});

// KRNL386 keeps its data segment's selector at 2 in each of its code segments, before the first function: that word is read where it is. A table with bytes in the
// file is carried by name as before.
CB_TEST("decompile.c_text.words_before_the_first_function_are_read_where_they_are", [] {
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lzexpand.dll");
    cb::fs::ScopedTempDir dir;
    dsc::NoKnowledge knowledge;
    dsc::NeDescription d = dsc::describe16(cb::formats::ne::Module::open_file(module), dir.path(), knowledge);
    d.where_map.clear();
    d.where_map.emplace(0x10000010, ct::SegOff{1, 0x10});
    cb::Bytes& code = d.images[1];
    code.assign(0x20, 0x90);
    std::fill_n(code.begin(), 0x10, std::uint8_t{0});
    code[8] = 0x12, code[9] = 0x34;
    code[0x10] = 0xC3;   // ret
    cb::translate::ctree::CodeReads reads;
    reads.reads = 2;
    reads.places = {{100, 2}, {200, 8}};
    reads.events = {{"read", {100, 2}}, {"read", {200, 8}}};
    reads.each = {{{100, 2}}, {{200, 8}}};
    const ct::internal::CodeData cd = ct::internal::code_segment_data({{"f", &reads}}, {{"f", ct::SegOff{1, 0x10}}}, d, module);
    CB_CHECK_EQ(cd.plan.size(), std::size_t(1));
    if (cd.plan.empty()) return;
    CB_CHECK_EQ(cd.plan[0].second.at(100), "(uint2)0x2");
    CB_CHECK_EQ(cd.plan[0].second.at(200), "(uint2)codebreaker_code_1.at_0008");
    // (what the check reads the original's segment for)
    CB_CHECK(!cd.report.at(1).left.empty() && cd.report.at(1).left[0] == "words before the first function, read where they are: 0002");
});

// The data segment's selector taken as a number is that number, not DS, in a function that does not set DS itself.
CB_TEST("decompile.c_text.the_data_segments_selector_as_a_number", [] {
    cb::translate::ctree::SegmentPlanInput in;
    in.functions = {{0x10000010, "f"}, {0x10000020, "g"}};
    in.where = {{0x10000010, {1, 0x10}}, {0x10000020, {1, 0x20}}};
    in.sites[1] = {{0x14, 2}, {0x24, 2}};
    in.code = {1};
    in.data_segment = 2;
    in.first_selector = 0x1000;
    in.data_as_value = {0x10000010};
    const cb::translate::ctree::Plans plans = cb::translate::ctree::segment_plan_of(in);
    CB_CHECK(has(plans.at("f").at("segment_values"), "codebreaker_data_segment()"));
    CB_CHECK(has(plans.at("g").at("segment_values"), "codebreaker_ds()"));
    // (and a function's own segment is CS where no fix-up names it: `push cs`)
    CB_CHECK(has(plans.at("f").at("segment_values"), "\"0x1000\":\"codebreaker_cs()\""));
});

// `mov eax, fs:[18h]`: WSHNETBS of Windows NT 4 took its heap from a variable nobody gave.
CB_TEST("decompile.c_text.a_function_of_windows_without_arguments_is_no_c_library_function", [] {
    const std::string calls = "  iVar1 = GetLastError();\n  wsprintfW(axStack_40,a1);\n  GetTickCount\n            ();\n  iVar2 = SetGetCurrent(1);\n", none;
    const std::vector<const std::string*> texts = {&none, &calls};
    CB_CHECK(ct::takes_no_arguments("KERNEL32", "GetLastError", texts));
    CB_CHECK(ct::takes_no_arguments("kernel32.dll", "GetTickCount", texts));
    CB_CHECK(ct::takes_no_arguments("KERNEL32", "GetCurrent", texts));   // (part of another's name)
    CB_CHECK(!ct::takes_no_arguments("USER32", "wsprintfW", texts));     // (nor by its case: `DbgPrint(a1)`)
    CB_CHECK(!ct::takes_no_arguments("KERNEL32", "SetGetCurrent", texts));
    CB_CHECK(!ct::takes_no_arguments("MSVCRT", "GetLastError", texts));
    CB_CHECK(!ct::takes_no_arguments("ntdll", "rand", texts));
});

CB_TEST("decompile.c_text.a_variable_no_machine_has_room_for_goes", [] {
    CB_CHECK_EQ(ct::without_impossible_locals("int4 f(int2 *a1)\n\n{\n  int2 aiStackY_7ffffffe [1073741539];\n  int4 iVar1;\n  \n  return 0;\n}\n"),
                "int4 f(int2 *a1)\n\n{\n  int4 iVar1;\n  \n  return 0;\n}\n");
    // one that is read, and one of an ordinary size, stay
    for (const std::string kept : {"  int2 aiStackY_7ffffffe [1073741539];\n  \n  return (int4)aiStackY_7ffffffe;\n", "  xunknown1 axStackY_b8 [128];\n  \n  return 0;\n"})
        CB_CHECK_EQ(ct::without_impossible_locals(kept), kept);
});

CB_TEST("decompile.c_text.a_read_through_fs_reads_the_threads_block", [] {
    CB_CHECK_EQ(ct::with_fs_reads("int4 f(void)\n\n{\n  int4 unaff_FS_OFFSET;\n  \n  return *(int4 *)(*(int4 *)(unaff_FS_OFFSET + 0x18) + 0x30);\n}\n"),
                "int4 f(void)\n\n{\n  \n  return *(int4 *)((int4)fs_dword(0x18) + 0x30);\n}\n");
    CB_CHECK_EQ(ct::with_fs_reads("if (*(char *)(unaff_FS_OFFSET + 0x14) != 0 && *(int4 **)(unaff_FS_OFFSET + g(i) * 4) == p)"),
                "if ((char)fs_byte(0x14) != 0 && (int4 *)fs_dword(g(i) * 4) == p)");
    // a store, an address and the chain of frames are not reads
    for (const std::string kept : {"  *(int4 *)(unaff_FS_OFFSET + 0xbe0) = 0;\n", "  g(&*(int4 *)(unaff_FS_OFFSET + 0xbe0));\n", "  *(int4 *)(unaff_FS_OFFSET + 4) += 1;\n",
                                   "  uVar1 = *unaff_FS_OFFSET;\n  *unaff_FS_OFFSET = &axStack_10;\n"})
        CB_CHECK_EQ(ct::with_fs_reads(kept), kept);
    // what is stored through it keeps the variable
    CB_CHECK(ct::with_fs_reads("  int4 unaff_FS_OFFSET;\n  \n  *(int4 *)(unaff_FS_OFFSET + 8) = *(int4 *)(unaff_FS_OFFSET + 4);\n").starts_with("  int4 unaff_FS_OFFSET;\n"));
});

// (ADVAPI32 of Windows NT 4 took its heap through a variable nobody set, and the HALs their task's descriptor)
CB_TEST("decompile.c_text.what_is_stored_through_fs_goes_to_the_threads_block", [] {
    CB_CHECK_EQ(ct::with_fs_base("\n  s_f_v *unaff_FS_OFFSET;\n  \n  unaff_FS_OFFSET->f_24 = 1;\n"), "\n  s_f_v *unaff_FS_OFFSET = (s_f_v *)fs_base();\n  \n  unaff_FS_OFFSET->f_24 = 1;\n");
    const std::vector<std::string> structs = {"struct s_f_v { uint1 _pad_0[24]; xunknown4 f_18; code * f_1c; int4 f_20; };"};   // (WIN32K's EngStretchBlt)
    CB_CHECK_EQ(ct::with_code_fields_counted("\n  s_f_v *psVar7;\n  s_g_v *q;\n  \n  (**(code **)(psVar7->f_1c + 0x5c))(psVar7->f_18 + 4,psVar7->f_20 + 8,q->f_1c + 4);\n  (*psVar7->f_1c)();\n", structs),
                "\n  s_f_v *psVar7;\n  s_g_v *q;\n  \n  (**(code **)((int4)psVar7->f_1c + 0x5c))(psVar7->f_18 + 4,psVar7->f_20 + 8,q->f_1c + 4);\n  (*psVar7->f_1c)();\n");
    CB_CHECK_EQ(ct::with_fs_base("\n  return *unaff_FS_OFFSET;\n"), "\n  return *unaff_FS_OFFSET;\n");
    CB_CHECK_EQ(ct::with_fs_base("\n  int4 unaff_FS_OFFSET;\n"), "\n  int4 unaff_FS_OFFSET = (int4)fs_base();\n");
    CB_CHECK_EQ(ct::with_fs_base("\n  xunknown4 *unaff_FS_OFFSET;\n"), "\n  xunknown4 *unaff_FS_OFFSET = (xunknown4 *)fs_base();\n");
});

CB_TEST("decompile.c_text.the_decompilers_words_are_said_in_c", [] {
    const auto is = [](const std::string& from, const std::string& to) { CB_CHECK_EQ(ct::with_c_words(from), to); };
    is("\n  (*(xunknown4 *)_f.xStack_14)((int4)a,b);\n", "\n  (*(code *)_f.xStack_14)((int4)a,b);\n");
    is("\n  if (*(int4 *)a1 == -1) {\n", "\n  if (*(int4 *)a1 == -1) {\n");
    is("\n  p = &(s_g_v *)_f.xStack_8->f_30;\n", "\n  p = &((s_g_v *)_f.xStack_8)->f_30;\n");
    is("\n  p = (int4 *)_f.psStack_8->f_30;\n", "\n  p = (int4 *)_f.psStack_8->f_30;\n");
    is("\n  *(BADSPACEBASE **)(iVar1 + 8) = a;\n", "\n  *(uint1 **)(iVar1 + 8) = a;\n");   // (WOW32's wowlock5)
    is("\n  code *pcVar1;\n  code cVar2;\n  \n  pcVar1[3] = (code)0x21;\n  q[3] = 1;\n", "\n  code *pcVar1;\n  uint1 cVar2;\n  \n  ((uint1 *)pcVar1)[3] = (uint1)0x21;\n  q[3] = 1;\n");
    is("\n  *(xunknown1 (*) [4])a3 = _f.axStack_58;\n", "\n  *(int4 *)a3 = *(int4 *)_f.axStack_58;\n");
    is("\n  _f.axStack_c = *(xunknown1 (*) [4])(p->f_ea0 + i * 4);\n", "\n  *(int4 *)_f.axStack_c = *(int4 *)(p->f_ea0 + i * 4);\n");
    is("\n  u = TaskRegister();\n  TaskRegister(0x28);\n", "\n  u = store_task_register();\n  load_task_register(0x28);\n");
    is("\n  u = LocalDescriptorTableRegister();\n  LocalDescriptorTableRegister(0);\n", "\n  u = store_local_table_register();\n  load_local_table_register(0);\n");
    is("\n  a1->f_10 = register0x00000010;\n  pxRamffdff60c = (xunknown1 *)register0x00000010;\n", "\n  a1->f_10 = stack_on_entry();\n  pxRamffdff60c = (xunknown1 *)stack_on_entry();\n");
    is("\n  pxVar6 = (xunknown4 *)register0x00000010;\n", "\n  pxVar6 = (xunknown4 *)register0x00000010;\n");
    is("\nint4 __cdecl _abnormal_termination(void)\n\n{\n", "\nint4 __cdecl library_abnormal_termination(void)\n\n{\n");
    is("\n  _abnormal_termination(0x76d4d7c0);\n", "\n  0 /* _abnormal_termination() */;\n");
    is("\n  fVar6 = (float10)CONCAT44(in_EAX,iStack_1c);\n", "\n  fVar6 = (float10)(int8)CONCAT44(in_EAX,iStack_1c);\n");
    is("\n  p = (s_x *)_abnormal_termination(a);\n", "\n  p = (s_x *)0 /* _abnormal_termination() */;\n");
    is("  __finally {\n    i = _abnormal_termination();\n  }\n", "  __finally {\n    i = _abnormal_termination();\n  }\n");
});

CB_TEST("decompile.c_text.a_c_function_kept_in_a_pointer_to_code", [] {
    const std::set<std::string> c = {"strncmp"};
    CB_CHECK_EQ(ct::with_c_functions_as_code("  p = strncmp;\n  i = strncmp(a,b,3);\n  if (p == strncmp) q = xstrncmp;\n", c), "  p = (code *)strncmp;\n  i = strncmp(a,b,3);\n  if (p == (code *)strncmp) q = xstrncmp;\n");
});

// `mov si, ax / push esi`: the argument is a short, and what was above it in ESI is the caller's.
CB_TEST("decompile.c_text.a_global_that_is_a_floating_number_is_declared_one", [] {
    CB_CHECK_EQ(ct::internal::ram_type("f", 8, false), "float8");
    CB_CHECK_EQ(ct::internal::ram_type("f", 4, false), "float4");
    CB_CHECK_EQ(ct::internal::ram_type("u", 8, false), "uint8");
    CB_CHECK(ct::internal::parse_ram_name("Ram01d37c00") == std::make_pair(string(), string("01d37c00")));
    CB_CHECK(!ct::internal::parse_ram_name("Ramstein0000") && !ct::internal::parse_ram_name("_Ram01d37c00"));
});

CB_TEST("decompile.c_text.the_variables_of_another_module_have_their_names", [] {
    const std::vector<string> places{"IofCallDriver", "KeTickCount", "KdDebuggerEnabled", "NtBuildNumber", "ExFreePool"};
    const string text = "  uVar6 = _KeTickCount;\n  if (KdDebuggerEnabled != (code)0x0) {\n    f(ExFreePool,_NtBuildNumber,\"_KeTickCount\");\n    iVar1 = iRame3a51004;\n  }\n";
    const string* const texts[] = {&text};
    const ct::internal::ImportedVariables found =
        ct::internal::imported_variables(places, {"_KeTickCount", "iRame3a51004", "KdDebuggerEnabled", "ExFreePool", "_NtBuildNumber", "_other"}, {"f", "IofCallDriver"}, {{0xE3A53000, {2}}}, texts);
    CB_CHECK(found.declarations() == std::vector<string>{"extern __declspec(dllimport) uint1 KdDebuggerEnabled;", "extern __declspec(dllimport) uint4 KeTickCount;",
                                                         "extern __declspec(dllimport) uint2 NtBuildNumber;"});
    CB_CHECK_EQ(found.named(text), string("  uVar6 = KeTickCount;\n  if (KdDebuggerEnabled != 0) {\n    f(ExFreePool,NtBuildNumber,\"_KeTickCount\");\n    iVar1 = iRame3a51004;\n  }\n"));
    CB_CHECK_EQ(found.named("  int4 a;   /* the original's _KeTickCount */\n  a = _KeTickCount + '\\'' + '\"';\n"), string("  int4 a;   /* the original's _KeTickCount */\n  a = KeTickCount + '\\'' + '\"';\n"));
    const string one = "  b = KdDebuggerEnabled == (code)0x1;\n";   // (NBF's only use of KeNumberProcessors)
    const string* const in_one[] = {&one};
    const ct::internal::ImportedVariables beside = ct::internal::imported_variables(places, {"KdDebuggerEnabled"}, {"f"}, {}, in_one);
    CB_CHECK(beside.declarations() == std::vector<string>{"extern __declspec(dllimport) uint1 KdDebuggerEnabled;"});
    CB_CHECK_EQ(beside.named(one), one);
    CB_CHECK_EQ(found.placed("#define iRame3a51004 (*(int4 *)0xe3a51004)", places), string("#define iRame3a51004 (*(int4 *)((char *)&KeTickCount + 4))"));
    CB_CHECK_EQ(found.placed("#define iRam00401014 (*(int4 *)0x00401014)", places), string("#define iRam00401014 (*(int4 *)0x00401014)"));
    CB_CHECK_EQ(ct::internal::without_stubs("DbgPrint_thunk(\"DbgPrint_thunk\",a1);", {{"DbgPrint_thunk", "DbgPrint"}}), string("DbgPrint(\"DbgPrint_thunk\",a1);"));
});

CB_TEST("decompile.c_text.locals_are_declared_as_what_they_hold", [] {
    CB_CHECK_EQ(ct::with_declared_locals("int4 f(void)\n\n{\n  code cVar1;\n  code cVar2;\n  code *pcVar3;\n  \n  cVar1 = *pcVar3;\n}\n"),
                std::string("int4 f(void)\n\n{\n  xunknown1 cVar1;\n  xunknown1 cVar2;\n  code *pcVar3;\n  \n  cVar1 = *pcVar3;\n}\n"));
    CB_CHECK_EQ(ct::with_declared_locals("int4 f(int4 a1,int4 a2)\n\n{\n  int4 iStackY_24;\n  \n  _iStackY_24 = CONCAT44(a2,a1);\n  return (int4)(_iStackY_24 * 100);\n}\n"),
                std::string("int4 f(int4 a1,int4 a2)\n\n{\n  int8 _iStackY_24;\n  \n  _iStackY_24 = CONCAT44(a2,a1);\n  return (int4)(_iStackY_24 * 100);\n}\n"));
    const std::string used = "int4 f(int4 a1,int4 a2)\n\n{\n  int4 iStackY_24;\n  \n  _iStackY_24 = CONCAT44(a2,a1);\n  return iStackY_24;\n}\n";
    CB_CHECK_EQ(ct::with_declared_locals(used), used);
    CB_CHECK_EQ(ct::with_declared_locals("  IO = CONCAT31(ram0x01d37c01,1);\n"), std::string("  IO = CONCAT31(uRam01d37c01,1);\n"));
});

CB_TEST("decompile.c_text.the_parts_of_a_number_of_80_bits", [] {
    const auto with = [](const std::string& text) { return ct::internal::with_parts_of_wide_numbers(text); };
    CB_CHECK_EQ(with("  u = (uint2)((unkuint10)(float10)codebreaker_float8(CONCAT44(a2,a1)) >> 0x40);\n"), std::string("  u = (uint2)(codebreaker_part10((float10)codebreaker_float8(CONCAT44(a2,a1)),8));\n"));
    CB_CHECK_EQ(with("  a = (int4)((unkuint10)_f.in[1] >> 0x20);\n  f(1);\n"), std::string("  a = (int4)(codebreaker_part10(_f.in[1],4));\n  f(1);\n"));
    CB_CHECK_EQ(with("  a1 = SUB104(fVar3 * 2.0,0);\n"), std::string("  a1 = codebreaker_part10(fVar3 * 2.0,0);\n"));
    CB_CHECK_EQ(with("  (*(uint8 *)&_f.at) = (BADTYPE)fVar10;\n"), std::string("  (*(uint8 *)&_f.at) = codebreaker_bits8(fVar10);\n"));
    CB_CHECK_EQ(with("  (*(uint8 *)((char *)&_f.at + 0)) = -(float8)(*(uint8 *)((char *)&_f.at + 0));\n  d = (float8)(*(uint8 *)p) + 1;\n  (*(uint8 *)p) = q;\n"),
                std::string("  (*(float8 *)((char *)&_f.at + 0)) = -(*(float8 *)((char *)&_f.at + 0));\n  d = (*(float8 *)p) + 1;\n  (*(uint8 *)p) = q;\n"));
    const std::string other = "  fscale((unkuint10)0x8000000000000000,(float10)0.5);\n  a = (unkuint10)b;\n";
    CB_CHECK_EQ(with(other), other);
    const std::string uses = "  a = codebreaker_part10(b,8);\n";
    const std::string* texts[] = {&uses};
    CB_CHECK(ct::internal::helpers_used(texts).find("static uint4 codebreaker_part10(float8 value, int4 at)") != std::string::npos);
});

// Windows NT 4's SAMSRV: a time, which is a structure of two words, is what SampAddDeltaTime gives back.
CB_TEST("decompile.c_text.a_number_of_64_bits_given_to_a_structure", [] {
    const auto with = [](const std::string& text) { return ct::internal::with_numbers_as_structures(text, {"AddDelta"}); };
    CB_CHECK_EQ(with("  sVar1 = (s_time)\n          AddDelta(a,\n            b);\n  _f.s = (s_time)AddDelta(1,2);\n"), std::string("  *(int8 *)&sVar1 = AddDelta(a,\n            b);\n  *(int8 *)&_f.s = AddDelta(1,2);\n"));
    const std::string other = "  sVar1 = (s_time)Another(a);\n  p = (s_time *)AddDelta(a,b);\n  x = (s_time)AddDelta;\n";
    CB_CHECK_EQ(with(other), other);
});

// Windows NT 4's AUTOCHK: one check within the last, 43 deep, was more than its own compiler reads.
CB_TEST("decompile.c_text.blocks_too_deep_for_a_compiler_are_a_label", [] {
    const auto nested = [](int deep, const std::string& behind) {
        std::string text = "int f(int a)\n\n{\n", in = "  ";
        for (int k = 0; k < deep; ++k, in += "  ") text += in + "if ((a & " + std::to_string(k) + ") !=\n" + in + "    0) {\n" + in + "  g(\"{\");\n";
        for (int k = 0; k < deep; ++k) in.resize(in.size() - 2), text += in + "}\n";
        return text + behind + "}\n";
    };
    const std::string made = ct::internal::with_shallow_blocks(nested(40, "none:\n  return 0;\n"));
    CB_CHECK(made.starts_with("int f(int a)\n\n{\n  if (!((a & 0) !=\n      0)) goto none;\n  g(\"{\");\n  if (!((a & 1) !=\n      0)) goto none;\n  g(\"{\");\n"));
    CB_CHECK(made.ends_with("  g(\"{\");\nnone:\n  return 0;\n}\n"));
    for (const std::string& same : {nested(30, "none:\n  return 0;\n"), nested(40, "  return 0;\n")}) CB_CHECK_EQ(ct::internal::with_shallow_blocks(same), same);
    // one with an `else`, or within a loop, goes on elsewhere
    std::string other = nested(40, "none:\n  return 0;\n");
    other.replace(other.find("  if"), 4, "  while");
    CB_CHECK_EQ(ct::internal::with_shallow_blocks(other), other);
});

// Windows NT 4's VIDEOPRT.SYS: a cast to a type of three bytes that C only has with four cleared nothing.
CB_TEST("decompile.c_text.the_low_three_bytes_of_a_number", [] {
    const auto with = [](const std::string& text) { return ct::internal::with_parts_of_wide_numbers(text); };
    CB_CHECK_EQ(with("  _f.x = (s_a *)(uint4)(unkuint3)_f.x;\n"), std::string("  _f.x = (s_a *)((uint4)_f.x & 0xffffff);\n"));
    CB_CHECK_EQ(with("  a = (uint4)\n      (unkuint3)((uint4)b >> 8) | c;\n"), std::string("  a = ((uint4)((uint4)b >> 8) & 0xffffff) | c;\n"));
    CB_CHECK_EQ(with("  a = f((uint4)(unkuint3)*(int4 *)(p + 1),(uint4)(unkuint3)q->f_4[2]);\n"),
                std::string("  a = f(((uint4)*(int4 *)(p + 1) & 0xffffff),((uint4)q->f_4[2] & 0xffffff));\n"));
    const std::string other = "  Var2 = (unkuint3)((uint4)iVar2 >> 8);\n  a = CONCAT13(1,(unkuint3)b);\n";
    CB_CHECK_EQ(with(other), other);
});

// Windows NT 4's NTBACKUP copies its arguments from the stack; NTVDM asks how long a segment is.
CB_TEST("decompile.c_text.the_stack_at_entry_and_the_length_of_a_segment", [] {
    const auto with = [](const std::string& text) { return ct::internal::with_parts_of_wide_numbers(text); };
    CB_CHECK_EQ(with("int4 f(int4 a1,s_a *a2)\n\n{\n  p = (xunknown4 *)register0x00000010;\n}\n"), std::string("int4 f(int4 a1,s_a *a2)\n\n{\n  p = (xunknown4 *)((int4)&a1 - 4);\n}\n"));
    for (const std::string other : {"int4 f(void)\n\n{\n  p = (xunknown4 *)register0x00000010;\n}\n", "int4 f(int4 a1)\n\n{\n  register0x00000010 = a1;\n}\n"}) CB_CHECK_EQ(with(other), other);
    const std::string asks = "  a = SegmentLimit(b | 7);\n";
    const std::string* texts[] = {&asks};
    CB_CHECK(ct::internal::helpers_used(texts).find("#define SegmentLimit(s) codebreaker_segment_limit(s)") != std::string::npos);
});

// OPENGL32 of Windows NT 4: a place of the stack that is a pointer first and a fraction later. NTOSKRNL: INVLPG.
CB_TEST("decompile.c_text.a_fraction_kept_in_a_pointers_variable", [] {
    CB_CHECK(ct::internal::fractions_taken("float8 __cdecl FindP(s_a *a1,float4 a2,float4 *a3)") == std::vector<bool>({false, true, false}));
    CB_CHECK(ct::internal::fractions_taken("int4 f(int4 a1)").empty());
    const std::map<std::string, std::vector<bool>, std::less<>> fractions = {{"FindP", {false, true, true}}};
    const auto with = [&](const std::string& text) { return ct::internal::with_fractions_kept_in_pointers(text, fractions); };
    CB_CHECK_EQ(with("int4 g(void)\n\n{\n  struct { s_a * psStack_8; float4 f; } _f;\n  s_b *p;\n  x = FindP(_f.a,_f.psStack_8,p);\n}\n"),
                std::string("int4 g(void)\n\n{\n  struct { s_a * psStack_8; float4 f; } _f;\n  s_b *p;\n  x = FindP(_f.a,*(float4 *)&_f.psStack_8,*(float4 *)&p);\n}\n"));
    const std::string other = "int4 g(float4 b)\n\n{\n  float4 c;\n  x = a *c;\n  x = FindP(a,c,b) + FindP(a,1.0);\n}\n";
    CB_CHECK_EQ(with(other), other);
    const std::string forgets = "  invlpg(a2);\n  halt_baddata();\n";
    const std::string* texts[] = {&forgets};
    CB_CHECK(ct::internal::helpers_used(texts).find("#define invlpg(p) codebreaker_invlpg((uint4)(p))") != std::string::npos);
    CB_CHECK(ct::internal::helpers_used(texts).find("#define halt_baddata() codebreaker_halt()") != std::string::npos);
});

CB_TEST("decompile.c_text.a_call_without_its_last_arguments_has_zeros_for_them", [] {
    const std::string text = "int4 __cdecl notify(int4 what,int4 of,int4 a3)\n\n{\n  notify(0,g(\",)\",notify(1)));\n  notify(1,2,3);\n  notify();\n  h = notify;\n}\n";
    CB_CHECK_EQ(ct::internal::with_all_arguments(text, {{"notify", 3}}),
                std::string("int4 __cdecl notify(int4 what,int4 of,int4 a3)\n\n{\n  notify(0,g(\",)\",notify(1,0,0)),0);\n  notify(1,2,3);\n  notify(0,0,0);\n  h = notify;\n}\n"));
    CB_CHECK_EQ(ct::internal::with_all_arguments(text, {}), text);
});

// The messages of Windows NT 4's PING: `NlsPutMsg(1,10000)` and `NlsPutMsg(1,0x2711,name)`, and the function takes only its third argument's address.
CB_TEST("decompile.c_text.a_function_with_an_open_list", [] {
    const std::string heading = "int4 __cdecl put(int4 id,int4 n,xunknown1 a3)";
    const std::string plain = heading + "\n\n{\n  xunknown1 *p;\n  \n  p = &a3;\n  return g(id,n,p);\n}\n";
    const std::string callers = "int4 f(int4 a1)\n\n{\n  put(1,10000);\n  put(1,g(2,\",)\"),a1);\n  return 0;\n}\n";
    std::string text = plain;
    const std::string* both[] = {&callers, &text};
    CB_CHECK_EQ(ct::internal::open_list("put", heading, text, both).value_or("none"), string("int4 __cdecl put(int4 id,int4 n,...)"));
    CB_CHECK_EQ(text, string("int4 __cdecl put(int4 id,int4 n,...)\n\n{\n  xunknown1 *p;\n  \n  p = (xunknown1 *)((int4 *)&n + 1);\n  return g(id,n,p);\n}\n"));
    // its value read, or every call with all of them: as it was
    std::string read = "int4 __cdecl put(int4 id,int4 n,xunknown1 a3)\n\n{\n  return g(id,n,&a3) + a3;\n}\n";
    const std::string* reads[] = {&callers, &read};
    CB_CHECK(!ct::internal::open_list("put", heading, read, reads));
    const std::string agrees = "int4 f(int4 a1)\n\n{\n  put(1,g(2,3),a1);\n  return 0;\n}\n";
    text = plain;
    const std::string* agree[] = {&agrees, &text};
    CB_CHECK(!ct::internal::open_list("put", heading, text, agree));
    // a definition the printer broke over two lines, and one that also reads what its callers give more of (FONTVIEW's FmtMessageBox, RASDD's WriteChannel)
    string broken = "int4 __cdecl\nput(int4 id,int4 n,\n    xunknown1 a3)\n\n{\n  p = &a3;\n  q = a3;\n}\n";
    const string more = "  put(1,2,3,4);\n  put(1,2);\n", fewer = "  put(1,2);\n";
    const string whole = "int4 __cdecl put(int4 id,int4 n,xunknown1 a3)";
    const string* only_fewer[] = {&fewer, &broken};
    CB_CHECK(!ct::internal::open_list("put", whole, broken, only_fewer));
    const string* with_more[] = {&more, &broken};
    CB_CHECK_EQ(ct::internal::open_list("put", whole, broken, with_more).value_or("none"), string("int4 __cdecl put(int4 id,int4 n,...)"));
    CB_CHECK_EQ(broken, string("int4 __cdecl put(int4 id,int4 n,...)\n\n{\n  p = (xunknown1 *)((int4 *)&n + 1);\n  q = *(xunknown1 *)((int4 *)&n + 1);\n}\n"));
    CB_CHECK_EQ(text, plain);
    // the first of them, used as a pointer: `->` and `[` would take the cast's place first
    string pointed = "int4 __cdecl\nput(int4 id,int4 n,s_put_a3 *a3)\n\n{\n  p = a3->f_4;\n  q = a3[1];\n  r = &a3;\n}\n";
    const string* of_pointed[] = {&more, &pointed};
    CB_CHECK(ct::internal::open_list("put", "int4 __cdecl put(int4 id,int4 n,s_put_a3 *a3)", pointed, of_pointed).has_value());
    CB_CHECK(pointed.find("(*(s_put_a3 * *)((int4 *)&n + 1))->f_4") != string::npos);
    CB_CHECK(pointed.find("(*(s_put_a3 * *)((int4 *)&n + 1))[1]") != string::npos);
});

CB_TEST("decompile.c_text.helpers_are_declared_where_they_are_used", [] {
    const std::string none = "int4 f(void)\n\n{\n  return g(\"_inp(1)\");\n}\n";
    const std::string* nothing[] = {&none};
    CB_CHECK_EQ(ct::internal::helpers_used(nothing), string());
    const std::string all = "  x = _inpw(a1);\n  pcVar1 = (code *)swi(3);\n  builtin_strncpy(p,\"HLP\",4);\n  q = DefWindowProcA;\n  CallWindowProcA(p);\n";
    const std::string* used[] = {&all};
    const std::string helpers = ct::internal::helpers_used(used);
    // the C runtime, which has _outp itself: not declared a second time, the others are; and its C is known for what it is
    const std::string runtimes = "/* 1 */\nunkuint6 __cdecl _outp(a1,a2)\nint4 a1;\nint4 a2;\n{\n  _outp(a1,a2);\n  return a2;\n}", reader = "int4 f(void)\n{\n  return _inp(0x60);\n}";
    const std::string* const of_runtime[] = {&runtimes, &reader};
    const std::string* const alone[] = {&runtimes};
    CB_CHECK_EQ(ct::defined_port(runtimes), string("_outp"));
    CB_CHECK_EQ(ct::defined_port(reader), string());
    CB_CHECK(ct::internal::helpers_used(of_runtime).find("void _outp(") == string::npos);
    CB_CHECK(ct::internal::helpers_used(of_runtime).find("#pragma intrinsic(_inp, _inpw, _inpd, _outpw, _outpd)") != string::npos);
    CB_CHECK_EQ(ct::internal::helpers_used(alone), string());
    CB_CHECK(helpers.find("#pragma intrinsic(_inp, _inpw,") != std::string::npos);
    CB_CHECK(helpers.find("static int4 swi_3(void) { __asm int 3 }\n") != std::string::npos);
    CB_CHECK(helpers.find("static void builtin_strncpy(") != std::string::npos);
    CB_CHECK(helpers.find("builtin_wcsncpy") == std::string::npos);
    CB_CHECK(ct::internal::handed_on("DefWindowProcA", used));
    CB_CHECK(!ct::internal::handed_on("CallWindowProcA", used));
    const string taken = "  p = (code *)V86TrapDRecovery;\n";   // (a use all the same: its function stays)
    const string* const one[] = {&taken};
    CB_CHECK(ct::internal::named_in("V86TrapDRecovery", one) && !ct::internal::named_in("TrapDRecovery", one) && !ct::internal::named_in("V86TrapD", one));
    CB_CHECK(ct::internal::called_with("_inpw", 1, used) && ct::internal::called_with("builtin_strncpy", 3, used) && ct::internal::called_with("DefWindowProcA", 4, used));
    CB_CHECK(!ct::internal::called_with("builtin_strncpy", 2, used) && !ct::internal::called_with("_inpw", 0, used));
    const std::string nested = "  a = f(g(1,2),\"a,(\",(b,c));\n  f(',',\n    x,y);\n";
    const std::string* in_it[] = {&nested};
    CB_CHECK(ct::internal::called_with("f", 3, in_it) && ct::internal::called_with("g", 2, in_it));
    // the Pentium's clock and model registers (Windows NT 4's HAL)
    // the tables of segments and interrupts: six bytes of a register, in the low ones of eight (Windows NT 4's HALs)
    const std::string tables = "x = sidt();\n  lgdt(x);\n";
    const std::string* in_tables[] = {&tables};
    const std::string with_tables = ct::internal::helpers_used(in_tables);
    CB_CHECK(with_tables.find("static uint8 codebreaker_sidt(void)\n") != std::string::npos && with_tables.find("__asm { sidt fword ptr place }") != std::string::npos &&
             with_tables.find("#define sidt() codebreaker_sidt()\n") != std::string::npos);
    CB_CHECK(with_tables.find("static void codebreaker_lgdt(uint8 place)\n") != std::string::npos && with_tables.find("sgdt") == std::string::npos && with_tables.find("lidt") == std::string::npos);
    const std::string pentium = "x = rdmsr(a);\n  wrmsr(a,x);\n  y = rdtsc();\n";
    const std::vector<const std::string*> of_pentium = {&pentium};
    const std::string registers = ct::internal::helpers_used(of_pentium);
    for (const char* name : {"#define rdtsc() codebreaker_rdtsc()\n", "#define rdmsr(n) codebreaker_rdmsr(n)\n", "#define wrmsr(n, v) codebreaker_wrmsr(n, v)\n"}) CB_CHECK(registers.find(name) != string::npos);
});

// XCHG with memory, as LZ32 of Windows 95 sets a flag: what stands around it is defined, once, and says that the C does not keep it one instruction
CB_TEST("decompile.c_text.a_locked_instruction_has_its_two_words_defined", [] {
    const std::string one = "int4 f(void)\n\n{\n  int4 iVar1;\n  \n  LOCK();\n  iVar1 = iRam00403000;\n  iRam00403000 = 0;\n  UNLOCK();\n  return iVar1;\n}\n";
    const std::string other = "void g(void)\n\n{\n  LOCK();\n  UNLOCK();\n  return;\n}\n";
    const std::string named = "void h(void)\n\n{\n  LOCKED(\"LOCK()\");\n  return;\n}\n";
    const std::string* both[] = {&one, &other};
    const std::string helpers = ct::internal::helpers_used(both);
    CB_CHECK(helpers.ends_with("#ifndef LOCK\n#define LOCK()\n#define UNLOCK()\n#endif\n"));
    CB_CHECK(helpers.find("Here it may be several.") != std::string::npos);
    CB_CHECK_EQ(helpers.find("#define LOCK()"), helpers.rfind("#define LOCK()"));
    const std::string* neither[] = {&named};
    CB_CHECK_EQ(ct::internal::helpers_used(neither), string());
});

CB_TEST("decompile.c_text.the_upper_half_of_a_callers_register_is_nothing", [] {
    const std::string shorts = "int4 f(int4 a1)\n\n{\n  xunknown4 unaff_ESI;\n  \n  g(CONCAT22((int2)((uint4)unaff_ESI >> 0x10),(xunknown2)a1));\n  return 0;\n}\n";
    CB_CHECK_EQ(ct::without_leftover_halves(shorts), "int4 f(int4 a1)\n\n{\n  \n  g(CONCAT22((int2)0,(xunknown2)a1));\n  return 0;\n}\n");
    // read whole somewhere, it is still something the code was given
    const std::string whole = "int4 f(void)\n\n{\n  int4 unaff_ESI;\n  \n  g((xunknown2)((uint4)unaff_ESI >> 0x10));\n  return unaff_ESI;\n}\n";
    CB_CHECK(ct::without_leftover_halves(whole).find("  int4 unaff_ESI;\n") != std::string::npos);
    const std::string given = "int4 f(void)\n\n{\n  int4 in_ECX;\n  \n  return (int2)((uint4)in_ECX >> 0x10);\n}\n";
    CB_CHECK_EQ(ct::without_leftover_halves(given), given);
});
