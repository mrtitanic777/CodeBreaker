// Tests of the module builder: what it decides without the tools (which functions go where, what a link line says, how an image is
// compared with the original, how the gate's verdicts are kept), with the pieces it is given replaced by recorded answers. A build with
// WinCompiler is the product check of the area (the 15 MINI.CAB modules, byte for byte), not a unit test.
#include "build/module.hpp"

#include <format>
#include <map>

#include "base/cache.hpp"
#include "build/module_internal.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/omf.hpp"
#include "l2/l2.hpp"

namespace {

using namespace cb;
using namespace cb::build::module;
namespace ir = cb::translate::ir;
namespace definitions = cb::build::definitions;

// A cache that holds what it is given.
class MtMemoryCache : public build::functions::BuildCache {
public:
    std::optional<Bytes> get(std::string_view kind, std::string_view key) override {
        ++gets;
        const auto it = held.find(std::string(kind) + "/" + std::string(key));
        return it == held.end() ? std::nullopt : std::optional<Bytes>(it->second);
    }
    void put(std::string_view kind, std::string_view key, ByteView value) override {
        held[std::string(kind) + "/" + std::string(key)] = Bytes(value.begin(), value.end());
    }
    std::map<std::string, Bytes> held;
    int gets = 0;
};

definitions::Export mt_export(std::uint32_t ordinal, std::optional<std::string> name, std::uint64_t address) {
    definitions::Export e;
    e.ordinal = ordinal;
    e.name = std::move(name);
    e.address = address;
    return e;
}

bool mt_has(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }

void mt_write(const std::filesystem::path& p, const Bytes& bytes) { fs::write_file(p, bytes); }

}  // namespace

CB_TEST("build.module.a_far_address_kept_as_a_number_is_right_only_while_its_function_is_there", [] {
    const std::vector<Built::KeptNumber> kept{{"1:0004 to 6:0000", "_sub_6_0000", 6, 0}, {"1:0014 to 6:0010", "_sub_6_0010", 6, 0x10}};
    CB_CHECK(internal::numbers_of_moved(kept, "0006:70ec*      _sub_6_0000\n0006:0010       _sub_6_0010\n") == std::vector<std::string>{"1:0004 to 6:0000"});
});

CB_TEST("build.module.name_function_pointer_stores_writes_the_two_words_as_the_functions_address", [] {
    const auto lookup = [](std::uint64_t va) -> std::optional<std::string> {
        if (va == 0x10481587) return "BEAR306";
        if (va == 0x10c00429) return "sub_25_0429";
        return std::nullopt;
    };
    // offset first, as WNDCLASS.lpfnWndProc is built; the neighbours stay
    const std::string offset_first = "  xStack_1c = 0x800;\n  xStack_1a = 0x1587;\n  xStack_18 = 0x1048;\n  xStack_16 = 0;\n";
    const std::string want_first =
        "  xStack_1c = 0x800;\n  xStack_1a = (uint2)(uint4)(void __far *)&BEAR306;\n  xStack_18 = (uint2)((uint4)(void __far *)&BEAR306 >> 16);\n  xStack_16 = 0;\n";
    CB_CHECK_EQ(name_function_pointer_stores(offset_first, lookup), want_first);
    // selector first
    CB_CHECK_EQ(name_function_pointer_stores("  a = 0x10c0;\n  b = 0x429;\n", lookup),
                "  a = (uint2)((uint4)(void __far *)&sub_25_0429 >> 16);\n  b = (uint2)(uint4)(void __far *)&sub_25_0429;\n");
    // two numbers that are no function's address, a store that is not a plain word, and a text with none: unchanged
    const std::string plain = "  a = 0x1587;\n  b = 0x1049;\n  c = 0x1587;\n  d = x + 0x1048;\n  e = 0x12345;\n";
    CB_CHECK_EQ(name_function_pointer_stores(plain, lookup), plain);
    CB_CHECK_EQ(name_function_pointer_stores("", lookup), "");
});

CB_TEST("build.module.name_function_offsets_beside_selectors_names_the_function_at_that_offset_of_the_segment", [] {
    const auto lookup = [](const std::string& anchor, std::uint64_t offset) -> std::optional<std::string> {
        if (anchor == "sub_10_009C" && offset == 0x1587) return "BEAR306";
        return std::nullopt;
    };
    const std::string selector = "  axStack_1c[2] = ((uint2)((uint4)(void __far *)&sub_10_009C >> 16));\n";
    CB_CHECK_EQ(name_function_offsets_beside_selectors("  axStack_1c[0] = 0x800;\n  axStack_1c[1] = 0x1587;\n" + selector + "  axStack_1c[3] = 0;\n", lookup),
                "  axStack_1c[0] = 0x800;\n  axStack_1c[1] = (uint2)(uint4)(void __far *)&BEAR306;\n" + selector + "  axStack_1c[3] = 0;\n");
    // an element of the frame structure
    CB_CHECK_EQ(name_function_offsets_beside_selectors("  codebreaker_frame.axStack_26[1] = 0x1587;\n" + selector, lookup),
                "  codebreaker_frame.axStack_26[1] = (uint2)(uint4)(void __far *)&BEAR306;\n" + selector);
    // the selector first, an offset that is no function there, and another segment's anchor: unchanged
    CB_CHECK_EQ(name_function_offsets_beside_selectors(selector + "  axStack_1c[3] = 0x1587;\n", lookup), selector + "  axStack_1c[3] = (uint2)(uint4)(void __far *)&BEAR306;\n");
    const std::string other = "  a = 0x1588;\n" + selector + "  b = 0x1588;\n  c = ((uint2)((uint4)(void __far *)&sub_11_0000 >> 16));\n";
    CB_CHECK_EQ(name_function_offsets_beside_selectors(other, lookup), other);
    // Windows 1.01 CLOCK: the SDK's WORD and DWORD, into a place written through a pointer
    const std::string sdk = "  *(WORD *)((BYTE *)(p) + 0x4) = ((WORD)((DWORD)(void __far *)&sub_10_009C >> 16));";
    CB_CHECK_EQ(name_function_offsets_beside_selectors("  *(WORD *)((BYTE *)(p) + 0x2) = 0x1587;\n" + sdk, lookup),
                "  *(WORD *)((BYTE *)(p) + 0x2) = (WORD)(DWORD)(void __far *)&BEAR306;\n" + sdk);
    // Windows 1.01 CARDFILE: a function at offset 0 of its segment, as a plain 0
    const auto at_zero = [](const std::string& anchor, std::uint64_t offset) -> std::optional<std::string> {
        if (anchor == "INDEXWNDPROC" && offset == 0) return "INDEXWNDPROC";
        return std::nullopt;
    };
    // (NETDI's property page: the 0 after the pointer is its own)
    const std::string page = "  p[11] = 0;\n  p[12] = ((WORD)((DWORD)(void __far *)&INDEXWNDPROC >> 16));\n  p[14] = 0;\n";
    const std::string named = "  p[11] = (WORD)(DWORD)(void __far *)&INDEXWNDPROC;\n  p[12] = ((WORD)((DWORD)(void __far *)&INDEXWNDPROC >> 16));\n  p[14] = 0;\n";
    CB_CHECK_EQ(name_function_offsets_beside_selectors(page, at_zero), named);
    CB_CHECK_EQ(name_function_offsets_beside_selectors(named, at_zero), named);
    // Windows 1.01 GDI: the two as arguments, the offset first (and an offset that is no function there: unchanged)
    CB_CHECK_EQ(name_function_offsets_beside_selectors("  KERNEL_67(0,((WORD)((DWORD)(void __far *)&INDEXWNDPROC >> 16)),8,0,a5);", at_zero),
                "  KERNEL_67((WORD)(DWORD)(void __far *)&INDEXWNDPROC,((WORD)((DWORD)(void __far *)&INDEXWNDPROC >> 16)),8,0,a5);");
    CB_CHECK_EQ(name_function_offsets_beside_selectors("  f(a,0x10,((WORD)((DWORD)(void __far *)&INDEXWNDPROC >> 16)));", at_zero),
                "  f(a,0x10,((WORD)((DWORD)(void __far *)&INDEXWNDPROC >> 16)));");
    const std::string cls = "      a1[2] = ((WORD)((DWORD)(void __far *)&INDEXWNDPROC >> 16));";
    CB_CHECK_EQ(name_function_offsets_beside_selectors("      a1[1] = 0;\n" + cls, at_zero), "      a1[1] = (WORD)(DWORD)(void __far *)&INDEXWNDPROC;\n" + cls);
});

CB_TEST("build.module.name_segment_function_pointers_names_the_function_at_that_offset", [] {
    const auto lookup = [](std::string_view anchor, std::uint64_t offset) -> std::optional<std::string> {
        if (anchor.empty() && offset == 0) return "ABOUT";
        if (anchor.empty() && offset == 0x36) return "CLOCKWNDPROC";
        if (anchor == "FNOPEN" && offset == 0x720) return "FNSAVE";
        return std::nullopt;
    };
    // Windows 1.01 CARDFILE: another function's segment
    CB_CHECK_EQ(name_segment_function_pointers("x = KERNEL_51(MK_FP(((WORD)((DWORD)(void __far *)&FNOPEN >> 16)), 0x720),param_1);", lookup),
                "x = KERNEL_51((void __far *)&FNSAVE,param_1);");
    const std::string elsewhere = "KERNEL_51(MK_FP(((WORD)((DWORD)(void __far *)&FNOPEN >> 16)), 0x721),a)";
    CB_CHECK_EQ(name_segment_function_pointers(elsewhere, lookup), elsewhere);
    CB_CHECK_EQ(name_segment_function_pointers("x = KERNEL_51(MK_FP(codebreaker_cs(), 0),a5);", lookup), "x = KERNEL_51((void __far *)&ABOUT,a5);");
    CB_CHECK_EQ(name_segment_function_pointers("f(MK_FP(codebreaker_cs(), 0x36), MK_FP(codebreaker_cs(), 0))", lookup),
                "f((void __far *)&CLOCKWNDPROC, (void __far *)&ABOUT)");
    // its own segment beside the number, as two arguments
    CB_CHECK_EQ(name_segment_function_pointers("f(6,0x36,codebreaker_cs());g(0x37,codebreaker_cs(),0,codebreaker_cs());", lookup),
                "f(6,((uint2)(uint4)(void __far *)&CLOCKWNDPROC),((uint2)((uint4)(void __far *)&CLOCKWNDPROC >> 16)));g(0x37,codebreaker_cs(),0,codebreaker_cs());");
    // no function there, or not a number: unchanged
    // (in the upper half of the segment, as the decompiler writes it: SYSDETMG's 4:DDF0)
    CB_CHECK_EQ(name_segment_function_pointers("f(-0xffca\n      ,codebreaker_cs());", lookup), "f(((uint2)(uint4)(void __far *)&CLOCKWNDPROC),((uint2)((uint4)(void __far *)&CLOCKWNDPROC >> 16)));");
    CB_CHECK_EQ(name_segment_function_pointers("f(-0xffca,codebreaker_cs());", lookup), "f(((uint2)(uint4)(void __far *)&CLOCKWNDPROC),((uint2)((uint4)(void __far *)&CLOCKWNDPROC >> 16)));");
    for (const std::string same : {"f(MK_FP(codebreaker_cs(), 0x37))", "f(MK_FP(codebreaker_cs(), n))", "f(MK_FP(codebreaker_cs(), ", ""})
        CB_CHECK_EQ(name_segment_function_pointers(same, lookup), same);
});

CB_TEST("build.module.name_function_numbers_names_a_place_set_passed_or_compared_beside_its_segment", [] {
    const auto lookup = [](std::string_view anchor, std::uint64_t offset) -> std::optional<std::string> {
        if (anchor == "FIRST" && offset == 0xdeb) return "CURSOR";
        if (anchor == "FIRST" && offset == 0x100d) return "ICON";
        if (anchor.empty() && offset == 0x2293) return "OWN";
        return std::nullopt;
    };
    const std::string segment = "((WORD)((DWORD)(void __far *)&FIRST >> 16))";
    // USER's INITAPP: which of two is set by number, and passed beside the segment
    CB_CHECK_EQ(name_function_numbers("  iVar2 = 0;\n  iVar2 = 0xdeb;\n  iVar2 = 0x100d;\n  iVar3 = 0x100d;\n  KERNEL_67(iVar2," + segment + ",3,0,a1);\n  iVar2 = 1;\n", lookup),
                "  iVar2 = 0;\n  iVar2 = (WORD)(DWORD)(void __far *)&CURSOR;\n  iVar2 = (WORD)(DWORD)(void __far *)&ICON;\n  iVar3 = 0x100d;\n  KERNEL_67(iVar2," + segment +
                    ",3,0,a1);\n  iVar2 = 1;\n");
    // a copy of CS
    CB_CHECK_EQ(name_function_numbers("  int unaff_CS = codebreaker_cs();\n  f(0x2293,unaff_CS);\n  return MAKELONG(0x2293,unaff_CS);\n  g(0x2293,other);\n", lookup),
                "  int unaff_CS = codebreaker_cs();\n  f(((uint2)(uint4)(void __far *)&OWN),unaff_CS);\n  return MAKELONG(((uint2)(uint4)(void __far *)&OWN),unaff_CS);\n  g(0x2293,other);\n");
    // compared, the segment beside it
    CB_CHECK_EQ(name_function_numbers("((a1->f_20 != 0x100d || (a1->f_22 != " + segment + ")))", lookup),
                "((a1->f_20 != ((WORD)(DWORD)(void __far *)&ICON) || (a1->f_22 != " + segment + ")))");
    // joined to one value, the segment first: MNMUT_'s UT_INITTASK
    CB_CHECK_EQ(name_function_numbers("USER_136(a,-4,CONCAT22(" + segment + ",0xdeb));\n  f(CONCAT22(codebreaker_cs(),0x2293),CONCAT22(" + segment + ",0xdec));", lookup),
                "USER_136(a,-4,CONCAT22(" + segment + ",((WORD)(DWORD)(void __far *)&CURSOR)));\n  f(CONCAT22(codebreaker_cs(),((uint2)(uint4)(void __far *)&OWN)),CONCAT22(" + segment +
                    ",0xdec));");
    // stored beside the segment, set in the branches before: DEFRAG's sub_3_48DE. What the variable was set to for another use is left
    CB_CHECK_EQ(name_function_numbers("  x = 0xdeb;\n  f(x);\n  if (a) {\n    x = 0xdeb;\n  }\n  else {\n    x = 0x100d;\n  }\n  *(WORD *)0x826 = x;\n  g_0828 = " + segment + ";\n", lookup),
                "  x = 0xdeb;\n  f(x);\n  if (a) {\n    x = (WORD)(DWORD)(void __far *)&CURSOR;\n  }\n  else {\n    x = (WORD)(DWORD)(void __far *)&ICON;\n  }\n  *(WORD *)0x826 = x;\n  g_0828 = " + segment + ";\n");
    CB_CHECK_EQ(name_function_numbers("  x = 0xdeb;\n  g_0828 = " + segment + ";\n  g_0826 = x;\n", lookup),
                "  x = (WORD)(DWORD)(void __far *)&CURSOR;\n  g_0828 = " + segment + ";\n  g_0826 = x;\n");
    // no function there, or another variable's segment: unchanged
    for (const std::string same : {"iVar2 = 0xdec; f(iVar2," + segment + ");", std::string("iVar2 = 0xdeb; f(iVar2,codebreaker_ss());"), std::string("a == 0x100d || b == 3")})
        CB_CHECK_EQ(name_function_numbers(same, lookup), same);
});

CB_TEST("build.module.parameters_set_beside_one_whose_address_is_handed_on_are_kept", [] {
    CB_CHECK_EQ(keep_parameter_block("int f(a1,a2,a3)\nint a1;\nint a2;\nint *a3;\n{\n  a1 = a2;\n  a2 = 1;\n  a3 = 0;\n  g((int)&a1);\n}\n"),
                "int f(a1,a2,a3)\nint a1;\nint volatile a2;\nint *volatile a3;\n{\n  a1 = a2;\n  a2 = 1;\n  a3 = 0;\n  g((int)&a1);\n}\n");
    for (const char* same : {"int f(a1,a2)\nint a1;\nint a2;\n{\n  a2 = 0;\n  g(a1 & a2, &a1->f_2);\n}\n", "int f(a1,a2)\nint a1;\nint a2;\n{\n  p->a2 = a2;\n  g(&a1);\n}\n"})
        CB_CHECK_EQ(keep_parameter_block(same), same);
});

CB_TEST("build.module.a_near_pointer_kept_in_a_word_of_the_data_is_the_functions_name", [] {
    const auto lookup = [](std::uint16_t word, std::uint16_t offset) -> std::optional<std::string> {
        if (word == 0x9a44 && offset == 0x282) return "sub_28_0282";
        if (word == 0x526 && offset == 0x9447) return "sub_18_9447";
        return std::nullopt;
    };
    CB_CHECK_EQ(name_near_pointers("  g_9a44 = 0x282;\n  g_9a46 = 0x282;\n  g_9a44 = 0x283;\n", lookup), "  g_9a44 = (uint2)sub_28_0282;\n  g_9a46 = 0x282;\n  g_9a44 = 0x283;\n");
    CB_CHECK_EQ(name_near_pointers("if (g_0526 == -0x6bb9) {", lookup), "if (g_0526 == (uint2)sub_18_9447) {");
});

CB_TEST("build.module.kept_as_asm_reads_module_function_and_reason", [] {
    const std::string text =
        "# functions the gate passes that a run of the whole module showed wrong\n"
        "user.exe sub_1_222B   leaves DS   # trailing comment\n"
        "USER.EXE f2\n"
        "other.dll g why not\n"
        "\n"
        "badline\n";
    const auto user = kept_as_asm(text, "user.exe");
    CB_CHECK_EQ(user.size(), 2u);
    CB_CHECK_EQ(user.at("sub_1_222B"), "leaves DS");
    CB_CHECK_EQ(user.at("f2"), "");
    CB_CHECK_EQ(kept_as_asm(text, "other.dll").at("g"), "why not");
    CB_CHECK(kept_as_asm(text, "kernel.exe").empty());
    CB_CHECK(kept_as_asm("", "user.exe").empty());
});

CB_TEST("build.module.name_of_stem_finds_the_function_that_has_it", [] {
    const std::map<std::string, std::string> stems = {{"alpha", "s01/f1"}, {"beta", "s01/f2"}};
    CB_CHECK_EQ(name_of_stem("s01/f2", stems).value(), "beta");
    CB_CHECK(!name_of_stem("s02/f1", stems));
});

// A 16-bit object with one near call at 0 to `external`, its public there, and `size` bytes.
Bytes mt_near_call(const std::string& symbol, const std::string& external, std::uint16_t size) {
    namespace omf = formats::omf;
    Bytes out;
    const auto put = [&](std::uint8_t type, std::initializer_list<Bytes> parts) {
        Bytes all;
        for (const Bytes& p : parts) all.insert(all.end(), p.begin(), p.end());
        const Bytes r = omf::record(type, all);
        out.insert(out.end(), r.begin(), r.end());
    };
    put(0x80, {omf::name("t")});
    put(0x96, {omf::name(""), omf::name("CODE4"), omf::name("MCODE")});
    put(0x98, {Bytes{0x28, static_cast<std::uint8_t>(size & 0xFF), static_cast<std::uint8_t>(size >> 8), 2, 3, 1}});
    put(0x8C, {omf::name(external), Bytes{0}});
    put(0x90, {Bytes{0, 1}, omf::name(symbol), Bytes{0, 0, 0}});
    put(0xA0, {Bytes{1, 0, 0, 0xE8, 0, 0}});
    put(0x9C, {Bytes{0x84, 0x01, 0x56, 0x01}});   // self-relative, a word at 1, of external 1
    put(0x8A, {Bytes{0}});
    return out;
}

CB_TEST("build.module.a_near_call_across_the_end_of_its_segment_is_found", [] {
    using namespace internal;
    fs::ScopedTempDir dir("cb-module");
    fs::write_file(dir.path() / "low.obj", mt_near_call("_low", "_high", 0x100));
    fs::write_file(dir.path() / "middle.obj", mt_near_call("_middle", "_low", 0x7F90));
    fs::write_file(dir.path() / "high.obj", mt_near_call("_high", "_middle", 0x10));
    const std::string link = "format windows dll\nfile low.obj\nfile middle.obj\nfile high.obj\n";
    const auto calls = near_across_the_end(dir.path(), link, "0004:0000      _low\r\n0004:0100*     _middle\r\n0004:8090+     _high\r\n");
    CB_CHECK_EQ(calls.size(), std::size_t(1));
    if (!calls.empty()) {
        CB_CHECK_EQ(calls[0].stem, std::string("low"));
        CB_CHECK_EQ(calls[0].at, 0u);
        CB_CHECK_EQ(calls[0].symbol, std::string("_high"));
    }
    CB_CHECK(near_across_the_end(dir.path(), link, "0004:0000 _low\n0004:0100 _middle\n0004:7000 _high\n").empty());
    CB_CHECK(near_across_the_end(dir.path(), link, "0004:0000 _low\n0004:0100 _middle\n0005:8090 _high\n").empty());
});

CB_TEST("build.module.the_fewest_functions_go_back_to_their_instructions", [] {
    std::size_t left = 9;
    const std::vector<std::string> got = internal::fewest_that_cover({{"a", "b"}, {"b"}, {}, {"c", "b"}, {"d"}}, left);
    const std::vector<std::string> expected{"b", "d"};
    CB_CHECK(got == expected);
    CB_CHECK_EQ(left, std::size_t(1));
    CB_CHECK(internal::is_without_room(internal::kAcrossTheEnd) && !internal::is_without_room("calls: original [], ours [f()]"));
});

CB_TEST("build.module.calls_across_the_end_are_only_counted_unless_asked_for", [] {
    using namespace internal;
    const std::vector<NearAcross> calls = {{"s04/f1", 4, 0x10, "_b"}, {"asm/frame04_00", 4, 0x20, "_a"}, {"asm/frame04_00", 4, 0x30, "_kept"}, {"s04/f3", 4, 0x40, "_kept"}};
    const std::map<std::string, std::string> stems = {{"a", "s04/f1"}, {"b", "s04/f2"}, {"c", "s04/f3"}, {"kept", "asm/f4"}};
    const std::map<std::string, std::string> symbols = {{"_a", "a"}, {"_b", "b"}, {"_c", "c"}, {"_kept", "kept"}};
    const auto may_go = [](const std::string& n) { return n != "c"; };
    {
        const fs::ScopedEnv off("CB_NEAR_WRAPS", std::nullopt);
        const AroundTheEnd got = around_the_end(calls, stems, symbols, may_go);
        CB_CHECK(got.go_back.empty());
        CB_CHECK_EQ(got.with_c, std::size_t(3));
        CB_CHECK_EQ(got.left, std::size_t(0));
    }
    const fs::ScopedEnv on("CB_NEAR_WRAPS", "1");
    const AroundTheEnd got = around_the_end(calls, stems, symbols, may_go);
    CB_CHECK(got.go_back == std::vector<std::string>{"a"});
    CB_CHECK_EQ(got.with_c, std::size_t(3));
    CB_CHECK_EQ(got.left, std::size_t(1));
});

CB_TEST("build.module.a_name_without_a_place_is_told", [] {
    const std::string map = "Address        Symbol\r\n0000:0000      _sub_2_6801\r\n0000:0000      _codebreaker_code_6\r\n0000:0113      __AHINCR\r\n"
                            "0000:0000      FIDRQQ\r\n0005:a275*     _codebreaker_code_5\r\n0002:0000      _sub_2_0000\r\n";
    // a far address kept as a number is right only while its function is there
    const std::vector<Built::KeptNumber> kept{{"1:0004 to 6:0000", "_sub_6_0000", 6, 0}, {"1:0014 to 6:0010", "_sub_6_0010", 6, 0x10}};
    CB_CHECK(internal::numbers_of_moved(kept, "0006:70ec*      _sub_6_0000\n0006:0010       _sub_6_0010\n") == std::vector<std::string>{"1:0004 to 6:0000"});
    const std::vector<std::string> names = internal::names_without_place(map, {"_sub_2_6801", "_sub_2_0000"});
    const std::vector<std::string> expected{"_sub_2_6801", "_codebreaker_code_6"};
    CB_CHECK(names == expected);
});

CB_TEST("build.module.the_data_segments_are_loaded_as_the_originals", [] {
    internal::Segments segs;
    segs[1].flags = 0x1C50;   // code: not told here
    segs[2].flags = 0x0C71;
    segs[3].flags = 0x0D01;
    formats::ne::Header header;
    header.autodata_segment = 3;
    header.flags = 0x0301;
    const std::vector<std::string> expected{"option oneautodata",
                                            "segment 'CODEBREAKER_SEGMENT_2' preload moveable shared",
                                            "segment class 'BEGDATA' loadoncall fixed nonshared",
                                            "segment class 'DATA' loadoncall fixed nonshared",
                                            "segment class 'BSS' loadoncall fixed nonshared",
                                            "segment class 'CONST' loadoncall fixed nonshared",
                                            "segment class 'STACK' loadoncall fixed nonshared"};
    CB_CHECK(internal::data_segment_lines(segs, header) == expected);
    header.flags = 0x0302;
    CB_CHECK_EQ(internal::data_segment_lines(segs, header).size(), expected.size() - 1);
    header.flags = 0x8301;   // a library's is single without a word
    CB_CHECK_EQ(internal::data_segment_lines(segs, header).size(), expected.size() - 1);
    segs[2].flags = 0x2C61;   // a 32-bit data segment (DIBENG's stack), in a module made for Windows 3 or later ...
    header.linker_version = 5;
    header.expected_windows_version = std::uint16_t{0x0400};
    CB_CHECK_EQ(internal::data_segment_lines(segs, header)[0], "segment 'CODEBREAKER_SEGMENT_2' preload fixed shared use32");
    header.linker_version = 4;   // ... in an older one the same bit is part of the discard priority
    CB_CHECK_EQ(internal::data_segment_lines(segs, header)[0], "segment 'CODEBREAKER_SEGMENT_2' preload fixed shared");
});

CB_TEST("build.module.the_data_of_a_code_segment_is_laid_out_as_the_original_has_it", [] {
    using namespace internal;
    const std::string header = "int before;\n_Packed struct codebreaker_code_4 {\n  BYTE at_010a[4];\n  BYTE __based(__segname(\"_CODE\")) *at_010e[2];\n  BYTE at_2250[2];\n"
                               "  void __far *at_2252[1];\n};\nextern _Packed struct codebreaker_code_4 x;\n_Packed struct codebreaker_code_5 {\n  BYTE at_0010[4];\n};\n";
    const auto layout = code_data_in_place(header, 4);
    CB_CHECK(layout.has_value());
    if (!layout) return;
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges{{0x10a, 0x112}, {0x2250, 0x2256}};
    CB_CHECK(layout->ranges == ranges);
    const std::size_t at = header.find("  BYTE at_2250");
    CB_CHECK_EQ(layout->header, header.substr(0, at) + "  unsigned char gap_0112[8510];\n" + header.substr(at));
    CB_CHECK_EQ(code_data_in_place(header, 5)->header, header);   // (one piece: as it was)
    CB_CHECK(!code_data_in_place(header, 6));
});

CB_TEST("build.module.pack_holes_puts_each_function_in_its_own_hole_when_it_fits", [] {
    using namespace internal;
    OrderedMap<std::string, std::uint32_t> size;
    size.insert_or_assign("a", 8);
    size.insert_or_assign("b", 0x20);
    // a fits its hole; b does not fit its own and takes the room the unclaimed hole has left
    const std::vector<HoleSpec> holes = {{0x10, 0x20, "a"}, {0x20, 0x30, "b"}, {0x30, 0x50, std::nullopt}};
    const Packed packed = pack_holes(holes, size, {}, {}, std::nullopt);
    CB_CHECK_EQ(packed.bins.size(), 3u);
    CB_CHECK_EQ(packed.bins[0].objects.size(), 1u);
    CB_CHECK_EQ(packed.bins[0].used, 0x18u);
    CB_CHECK(packed.bins[1].objects.empty());
    CB_CHECK_EQ(packed.bins[2].objects.size(), 1u);
    CB_CHECK_EQ(packed.bins[2].objects[0].second, "b");
    CB_CHECK(packed.no_room_far.empty() && packed.no_room_near.empty());
});

CB_TEST("build.module.pack_holes_aligns_to_a_word_and_says_who_found_no_room", [] {
    using namespace internal;
    OrderedMap<std::string, std::uint32_t> size;
    size.insert_or_assign("odd", 4);
    size.insert_or_assign("big", 0x100);
    size.insert_or_assign("near_big", 0x100);
    const std::set<std::string> near = {"near_big"};
    const std::vector<HoleSpec> holes = {{0x11, 0x20, "odd"}, {0x20, 0x30, "big"}, {0x30, 0x40, "near_big"}};
    const Packed packed = pack_holes(holes, size, near, {}, std::nullopt);
    CB_CHECK_EQ(packed.bins[0].objects[0].first, 1u);   // (a hole that starts on an odd byte: the object is aligned)
    CB_CHECK_EQ(packed.bins[0].used, 0x16u);
    CB_CHECK_EQ(packed.no_room_far.size(), 1u);
    CB_CHECK_EQ(packed.no_room_far[0], "big");
    CB_CHECK_EQ(packed.no_room_near.size(), 1u);
    CB_CHECK_EQ(packed.no_room_near[0], "near_big");
});

CB_TEST("build.module.pack_holes_keeps_what_was_below_the_cut_below_it", [] {
    using namespace internal;
    OrderedMap<std::string, std::uint32_t> size;
    size.insert_or_assign("low", 0x30);   // too big for its own hole
    size.insert_or_assign("tiny", 0x4);
    const std::vector<HoleSpec> holes = {{0x00, 0x10, "low"}, {0x10, 0x18, "tiny"}, {0x40, 0x80, std::nullopt}};
    // without a limit `low` goes to the free hole; with the segment cut at 0x20 it may not (the hole ends past the cut)
    CB_CHECK(pack_holes(holes, size, {}, {}, std::nullopt).no_room_far.empty());
    const Packed cut = pack_holes(holes, size, {}, {}, 0x20u);
    CB_CHECK_EQ(cut.no_room_far.size(), 1u);
    CB_CHECK_EQ(cut.no_room_far[0], "low");
});

// A function whose place is a number in the segment's data (SUWIN's table of window procedures at 1:0082) starts there, or a jump to it does.
CB_TEST("build.module.pack_holes_keeps_a_pinned_function_at_its_place", [] {
    using namespace cb::build::module::internal;
    const std::vector<HoleSpec> holes = {{0x10, 0x20, "a"}, {0x20, 0x30, "b"}, {0x30, 0x60, "c"}};
    OrderedMap<std::string, std::uint32_t> size;
    size.insert_or_assign("a", 0x18);
    size.insert_or_assign("b", 0x8);
    size.insert_or_assign("c", 0x10);
    for (const bool joined : {false, true}) {
        const Packed fits = pack_holes(holes, size, {}, {}, std::nullopt, true, joined, {"b"});
        bool at_b = false;
        for (const Bin& bin : fits.bins) at_b |= bin.lo == 0x20 && !bin.objects.empty() && bin.objects[0].second == "b" && bin.objects[0].first == 0;
        CB_CHECK(at_b);
        const Packed jumps = pack_holes(holes, size, {}, {}, std::nullopt, true, joined, {"a"});
        CB_CHECK(!jumps.bins.empty() && !jumps.bins[0].objects.empty() && jumps.bins[0].lo == 0x10 && jumps.bins[0].objects[0].second == kJumpMark + "a");
        std::size_t times = 0;
        for (const Bin& bin : jumps.bins)
            for (const auto& [pad, name] : bin.objects) times += name == "a";
        CB_CHECK_EQ(times, 1u);
    }
});

CB_TEST("build.module.places_in_data_are_the_words_no_instruction_holds", [] {
    Bytes blob(0x40, 0);
    blob[2] = 0x20;   // (in an instruction)
    blob[9] = 0x30;   // (in the data, at an odd place)
    blob[0x22] = 0x20;   // (in a hole)
    std::vector<bool> known(0x40, false);
    for (int k = 0; k < 8; ++k) known[static_cast<std::size_t>(k)] = true;
    CB_CHECK(cb::build::module::internal::places_in_data(blob, known, 0, {{0x20, 0x30}, {0x30, 0x40}}) == std::set<std::uint32_t>{0x30});
});

CB_TEST("build.module.pack_holes_finds_room_for_what_has_no_hole_of_its_own", [] {
    using namespace cb::build::module::internal;
    const std::vector<HoleSpec> holes = {{0x10, 0x20, "a"}, {0x20, 0x40, "b"}};
    OrderedMap<std::string, std::uint32_t> size;
    size.insert_or_assign("a", 0x10u);
    size.insert_or_assign("b", 0x10u);
    size.insert_or_assign("code05", 0x8u);
    for (const bool joined : {false, true}) {
        const Packed packed = pack_holes(holes, size, {"code05"}, {}, std::nullopt, true, joined);
        CB_CHECK(std::any_of(packed.bins.begin(), packed.bins.end(), [](const Bin& bin) {
            return std::any_of(bin.objects.begin(), bin.objects.end(), [](const auto& o) { return o.second == "code05"; });
        }));
    }
    size.insert_or_assign("code05", 0x80u);
    CB_CHECK_EQ(pack_holes(holes, size, {"code05"}, {}, std::nullopt).no_room_near.size(), 1u);
});

CB_TEST("build.module.pack_holes_joins_the_holes_side_by_side", [] {
    using namespace internal;
    OrderedMap<std::string, std::uint32_t> size;
    size.insert_or_assign("a", 0x18);
    size.insert_or_assign("b", 0x08);
    size.insert_or_assign("c", 0x10);
    // a and b fit their two holes only together; what assembly stands before c's keeps its place
    const std::vector<HoleSpec> holes = {{0x10, 0x20, "a"}, {0x20, 0x30, "b"}, {0x40, 0x50, "c"}};
    CB_CHECK_EQ(pack_holes(holes, size, {}, {}, std::nullopt).no_room_far.size(), 1u);
    const Packed packed = pack_holes(holes, size, {}, {}, std::nullopt, true, true);
    CB_CHECK(packed.no_room_far.empty() && packed.no_room_near.empty());
    CB_CHECK_EQ(packed.bins.size(), 2u);
    CB_CHECK_EQ(packed.bins[0].lo, 0x10u);
    CB_CHECK_EQ(packed.bins[0].hi, 0x30u);
    CB_CHECK_EQ(packed.bins[0].used, 0x30u);
    CB_CHECK_EQ(packed.bins[1].lo, 0x40u);
    // (not over the cut)
    CB_CHECK_EQ(pack_holes(holes, size, {}, {}, 0x20u, true, true).bins.size(), 3u);
});

CB_TEST("build.module.resident_limit_of_finds_the_realloc_of_cs", [] {
    using namespace internal;
    // mov cx, 0A940h / push cs / push dx / push cx / push dx
    const Bytes code = {0x90, 0x90, 0xB9, 0x40, 0xA9, 0x0E, 0x52, 0x51, 0x52, 0x0E, 0x90, 0x90};
    CB_CHECK_EQ(resident_limit_of(code).value(), 0xA940u);
    CB_CHECK(!resident_limit_of(Bytes{0x90, 0x90, 0x90}));
    CB_CHECK(!resident_limit_of(Bytes{}));
});

CB_TEST("build.module.result_in_ax_is_where_the_function_loads_what_it_returns", [] {
    using namespace internal;
    const Bytes loads = {0xB8, 0x05, 0x00, 0xC3};   // mov ax, 5 / ret
    CB_CHECK_EQ(result_in_ax(loads, 0, 4).value(), 0u);
    const Bytes gives_back = {0x50, 0x58, 0xC3};     // push ax / pop ax / ret: its own AX given back
    CB_CHECK(!result_in_ax(gives_back, 0, 3));
});

CB_TEST("build.module.beyond_c_is_interrupts_off_and_an_answer_in_the_carry", [] {
    using namespace internal;
    const Bytes off = {0xFA, 0xFF, 0x5E, 0xFC, 0xFB, 0xCB};   // cli / call far [bp-4] / sti / retf
    CB_CHECK(beyond_c(off, 0, 6).starts_with("turns interrupts off"));
    const Bytes asks = {0xB8, 0x00, 0x01, 0xFF, 0x5E, 0xFA, 0x73, 0x00, 0xCB};   // mov ax, 100h / call far [bp-6] / jnc
    CB_CHECK(beyond_c(asks, 0, 9).starts_with("a routine it calls through a pointer"));
    const Bytes plain = {0xFF, 0x5E, 0xFA, 0x0B, 0xC0, 0x74, 0x00, 0xCB};   // call far [bp-6] / or ax, ax / jz
    CB_CHECK(beyond_c(plain, 0, 8).empty());
    CB_CHECK(beyond_c(off, 1, 4).empty());
});

CB_TEST("build.module.stand_in_from_header_declares_what_the_header_declares", [] {
    using namespace internal;
    const std::string header = "#define X 1\nint __stdcall Foo(int a, int b);\nextern long Bar(void);\n";
    CB_CHECK_EQ(stand_in_from_header(header, "_Foo@8").value(), "int __stdcall Foo(int a, int b)\n{\n  return 0;\n}\n");
    CB_CHECK_EQ(stand_in_from_header(header, "Bar_").value(), "long Bar(void)\n{\n  return 0;\n}\n");
    // never declared: what a call to an undeclared name assumes, or __stdcall with the words its symbol says
    CB_CHECK_EQ(stand_in_from_header(header, "_Baz@8").value(), "int __stdcall Baz(int a0, int a1)\n{\n  return 0;\n}\n");
    CB_CHECK_EQ(stand_in_from_header(header, "_Baz@0").value(), "int __stdcall Baz(void)\n{\n  return 0;\n}\n");
    CB_CHECK_EQ(stand_in_from_header(header, "Qux").value(), "int Qux()\n{\n  return 0;\n}\n");
    CB_CHECK(!stand_in_from_header(header, "?Odd@@YAXXZ"));
});

CB_TEST("build.module.whole_file_image_says_the_whole_file_is_the_image", [] {
    fs::ScopedTempDir dir("cb-module");
    // an original whose MZ header says its whole file (pages * 512 covers the size), and a stub alone
    Bytes whole(0x400, 0);
    whole[0] = 'M';
    whole[1] = 'Z';
    whole[2] = 0;
    whole[4] = 2;   // 2 pages
    Bytes stub = whole;
    stub[4] = 1;    // 1 page: the header covers less than the file
    Bytes image(0x1234, 7);
    image[0] = 'M';
    image[1] = 'Z';
    mt_write(dir.path() / "whole.exe", whole);
    mt_write(dir.path() / "stub.exe", stub);
    mt_write(dir.path() / "image.bin", image);
    whole_file_image(dir.path() / "stub.exe", dir.path() / "image.bin");
    CB_CHECK(fs::read_file(dir.path() / "image.bin") == image);   // (a stub alone: nothing to do)
    whole_file_image(dir.path() / "whole.exe", dir.path() / "image.bin");
    const Bytes patched = fs::read_file(dir.path() / "image.bin");
    CB_CHECK_EQ(patched.size(), image.size());
    CB_CHECK_EQ(patched[2] | patched[3] << 8, 0x1234 % 512);
    CB_CHECK_EQ(patched[4] | patched[5] << 8, (0x1234 + 511) / 512);
    CB_CHECK(Bytes(patched.begin() + 6, patched.end()) == Bytes(image.begin() + 6, image.end()));
});

CB_TEST("build.module.report_says_why_nothing_linked", [] {
    Built b("C:/corpus/Lz32.DLL", "pe");
    CB_CHECK_EQ(b.name, "lz32.dll");
    b.error = "link: nothing";
    CB_CHECK_EQ(b.report(), "lz32.dll: NOT BUILT: link: nothing");
    b.carried_report = "as another process wrote it";
    CB_CHECK_EQ(b.report(), "as another process wrote it");
});

CB_TEST("build.module.report_counts_stand_ins_and_names_what_was_not_carried", [] {
    fs::ScopedTempDir dir("cb-module");
    mt_write(dir.path() / "orig.dll", Bytes(1000, 1));
    mt_write(dir.path() / "built.dll", Bytes(500, 1));
    Built b(dir.path() / "orig.dll", "ne");
    b.image = dir.path() / "built.dll";
    b.functions = 10;
    b.with_text = 8;
    b.rejected.insert_or_assign("f", "E1: no");
    b.absent = {"g"};
    b.data_error = "the data does not compile: x";
    b.entry = "none, as in the original";
    b.format_same = true;
    b.exports_total = 3;
    b.exports_same = 2;
    b.exports_missing.push_back({mt_export(3, std::nullopt, 0), "in the build as None"});
    b.imports_built = 1;
    b.imports_original = 2;
    const std::string report = b.report();
    CB_CHECK(report.starts_with("orig.dll: linked, 500 bytes (the original is 1000: 50%)\n"));
    CB_CHECK(mt_has(report, "8 with reconstructed C, 7 compiled, 1 rejected by the compiler (stand-ins)"));
    CB_CHECK(mt_has(report, "1 called but not reconstructed (stand-ins), 0 left unresolved"));
    CB_CHECK(mt_has(report, "data        NOT CARRIED: the data does not compile: x"));
    CB_CHECK(mt_has(report, " for other reasons\n  WITHOUT ITS DATA: the data does not compile: x\n"));   // (beside the summary, where it is seen)
    CB_CHECK(mt_has(report, "  WITHOUT 2 OF ITS FUNCTIONS (stand-ins do nothing in their place): g, f\n"));
    CB_CHECK(mt_has(report, "missing: (no name) @3 -- in the build as None"));
    CB_CHECK(mt_has(report, "resources   the original has none"));
    b.is_data_misplaced = true;
    b.data_error = "the data did not land at the start of the automatic data segment";
    b.resources.emplace().error = "the resource compiler rejected the file: y";
    b.left_out = {"the interrupt routines: z"};
    CB_CHECK(mt_has(b.report(), "  ITS DATA IS NOT IN ITS PLACE: the data did not land at the start of the automatic data segment\n"
                                "  WITHOUT ITS RESOURCES: the resource compiler rejected the file: y\n  WITHOUT the interrupt routines: z\n"));
    b.rejected = {};
    b.absent = {};
    b.data_error.clear();
    b.resources.reset();
    b.left_out.clear();
    b.checked_without = "pcodecheck.exe";
    CB_CHECK(mt_has(b.report(), " for other reasons\n  CHECKED WITHOUT pcodecheck.exe: functions may be kept as C that the full check refuses\n"));
    b.checked_without.clear();
    CB_CHECK(!mt_has(b.report(), "WITHOUT") && !mt_has(b.report(), "NOT IN ITS PLACE"));     // (nothing lacks: nothing is said)
});

CB_TEST("build.module.what_is_missing_is_named_with_the_reason", [] {
    Built b("orig.dll", "pe");
    CB_CHECK_EQ(internal::missing_parts(b), "");
    b.assembled.insert_or_assign("h", "its C does not compile");   // (its own instructions are there: it is not missing)
    b.assembly_refused.insert_or_assign("h", "x");
    CB_CHECK_EQ(internal::missing_parts(b), "");
    b.absent = {"_sin"};
    CB_CHECK_EQ(internal::missing_parts(b), "1 of its functions are missing: _sin (called, and nothing here is that function)");
    b.rejected.insert_or_assign("f", "C2065: 'x'");
    b.undefined = {"_y"};
    const std::string all = "3 of its functions are missing: f (its C does not compile: C2065: 'x'); _sin (called, and nothing here is that function); _y (in none of the objects)";
    CB_CHECK_EQ(internal::missing_parts(b), all + "; the instructions of h cannot be used: x");
    b.data_error = "the module has no relocation table";
    CB_CHECK_EQ(internal::missing_parts(b), all + "; its data is missing, and the original's instructions cannot be used: the module has no relocation table");
    b.absent = {}, b.rejected = {}, b.undefined = {};
    CB_CHECK_EQ(internal::missing_parts(b), "its data is missing: the module has no relocation table");
});

// The counts of the first lines leave out what the compiler refused and the original's instructions stand in for: a line of its own says it.
CB_TEST("build.module.report_tells_where_the_code_comes_from", [] {
    fs::ScopedTempDir dir("cb-module");
    mt_write(dir.path() / "orig.dll", Bytes(1000, 1));
    mt_write(dir.path() / "built.dll", Bytes(500, 1));
    Built b(dir.path() / "orig.dll", "pe");
    b.image = dir.path() / "built.dll";
    b.functions = b.with_text = 10;
    CB_CHECK(mt_has(b.report(), "from C      10 of 10 functions; the original's instructions: 0 because the compiler refused their C, 0 because their C was not seen to be right, 0 for other reasons\n"));
    b.refused = {{"f", "E1: no"}, {"g", "E2: no"}, {"h", "E3: no"}, {"m", "E4: no"}};
    b.rejected = {{"h", "E3: no"}};         // (a stand-in)
    b.assembled = {{"f", "the compiler rejects its C: E1: no"},
                   {"g", "its C reads what nothing gave"},
                   {"m", "its C is not seen to do what it does: E4: no"},
                   {"i", "its C is not seen to do what it does: ret-differs"},
                   {"j", "too little of it ran to say its C does what it does: truncated"},
                   {"k", "its C is not used: returns"},
                   {"l", "an import's stub: one jump"}};
    b.gated = {{"k", "returns: original 1, ours 2"}};
    CB_CHECK(mt_has(b.report(), "from C      2 of 10 functions; the original's instructions: 2 because the compiler refused their C, 3 because their C was not seen to be right, "
                                "2 for other reasons (the compiler refused the C of 1 of these as well)\n"));
    CB_CHECK(mt_has(b.report(), "              the compiler refused f: E1: no\n              the compiler refused g: E2: no\n              the compiler refused m: E4: no\n"));
});

// A function found the same on inputs that never ran a part of it is told apart from one that was run whole, the least run first.
CB_TEST("build.module.report_tells_how_much_of_each_function_was_run", [] {
    fs::ScopedTempDir dir("cb-module");
    mt_write(dir.path() / "orig.dll", Bytes(1000, 1));
    mt_write(dir.path() / "built.dll", Bytes(500, 1));
    Built b(dir.path() / "orig.dll", "ne");
    b.image = dir.path() / "built.dll";
    CB_CHECK(!mt_has(b.report(), "checked"));   // (no gate ran: nothing is claimed)
    b.checked = {{"whole", "paths 2 (all), ran 20 of 20 instructions, 2 of 2 calls"}};
    CB_CHECK(mt_has(b.report(), "1 functions' C did what the original does: 1 with every instruction of the original run"));
    CB_CHECK(!mt_has(b.report(), "NOT WHOLLY CHECKED"));
    b.checked["most"] = "paths 9, ran 199 of 200 instructions, 5 of 5 calls";
    b.checked["little"] = "paths 2 (all), ran 40 of 823 instructions, 2 of 44 calls; not run: 1200";
    b.checked["silent"] = "";   // (a verdict that does not say how much ran is not one that all did)
    const std::string report = b.report();
    CB_CHECK(mt_has(report, "4 functions' C did what the original does: 1 with every instruction of the original run"));
    CB_CHECK(mt_has(report, "3 NOT WHOLLY CHECKED: part of the original was never run or compared (2 of them less than half of it run)"));
    CB_CHECK(!mt_has(report, "through a pointer"));
    CB_CHECK(mt_has(report, "silent 0%, little 4%, most 99%"));
    b.checked["pointer"] = "paths 2 (all), ran 20 of 20 instructions, 2 of 2 calls; arguments not known: BE93";   // (all of it ran, and yet not all was compared)
    CB_CHECK(mt_has(b.report(), "5 functions' C did what the original does: 1 with every instruction of the original run"));
    CB_CHECK(mt_has(b.report(), "1 call through a pointer with arguments that could not be compared"));
    b.checked.erase("pointer");
    for (int i = 0; i < 100; ++i) b.checked[std::format("f{}", i)] = "ran 9 of 10 instructions, 0 of 0 calls";
    CB_CHECK(mt_has(b.report(), "and 43 more: checked.txt in the build's folder"));
});

// One whose C could not be judged is not said to differ.
CB_TEST("build.module.report_tells_the_functions_not_judged_from_those_that_differ", [] {
    fs::ScopedTempDir dir("cb-module");
    mt_write(dir.path() / "orig.dll", Bytes(1000, 1));
    mt_write(dir.path() / "built.dll", Bytes(500, 1));
    Built b(dir.path() / "orig.dll", "ne");
    b.image = dir.path() / "built.dll";
    b.gated.insert_or_assign("a", std::string(cb::build::module::internal::kNotJudged) + "not judged: overruns its frame");
    CB_CHECK(!mt_has(b.report(), "C differs from the original"));
    b.gated.insert_or_assign("b", "returns: original 1, ours 2");
    const std::string report = b.report();
    CB_CHECK(mt_has(report, "gated       1 functions' C differs from the original (rebuilt from their instructions)\n              b: returns"));
    CB_CHECK(mt_has(report, "not judged  1 functions' C could not be judged (rebuilt from their instructions)\n              a: its C could not be judged"));
});

CB_TEST("build.module.check_compares_format_exports_and_imports", [] {
    fs::ScopedTempDir dir("cb-module");
    mt_write(dir.path() / "orig.dll", Bytes(64, 1));
    mt_write(dir.path() / "built.dll", Bytes(64, 2));
    definitions::Interface original, built;
    original.library = built.library = true;
    original.exports = {mt_export(1, "Alpha", 0x100), mt_export(2, "Beta", 0x200), mt_export(3, std::nullopt, 0x300), mt_export(4, "Delta", 0x400)};
    built.exports = {mt_export(1, "Alpha", 0x100), mt_export(2, "Gamma", 0x200), mt_export(3, "ordinal_3", 0x300)};
    original.imports = {{"KERNEL32", std::string("Sleep")}};
    built.imports = {{"KERNEL32", std::string("Sleep")}, {"USER32", std::uint32_t{5}}, {"GDI32", std::string("Line")}};
    Services services;
    services.interface_of = [&](const std::filesystem::path& p) { return p.filename() == "orig.dll" ? original : built; };
    Built b(dir.path() / "orig.dll", "pe");
    b.image = dir.path() / "built.dll";
    b.stand_in_addresses.insert(Address(std::uint64_t{0x100}));
    ModuleBuilder(services).check(b);
    CB_CHECK(b.format_same);
    CB_CHECK_EQ(b.exports_total, 4u);
    CB_CHECK_EQ(b.exports_same, 2u);          // Alpha, and the one with no name that the linker names ordinal_3
    CB_CHECK_EQ(b.exports_on_stand_ins, 1u);  // Alpha is at a function the compiler rejected
    CB_CHECK_EQ(b.exports_missing.size(), 2u);
    CB_CHECK_EQ(b.exports_missing[0].what.ordinal, 2u);
    CB_CHECK_EQ(b.exports_missing[0].why, "in the build as 'Gamma'");
    CB_CHECK_EQ(b.exports_missing[1].why, "in the build as None");
    CB_CHECK_EQ(b.imports_original, 1u);
    CB_CHECK_EQ(b.imports_built, 3u);
    CB_CHECK_EQ(b.imports_extra.size(), 2u);
    CB_CHECK_EQ(b.imports_extra[0].module, "GDI32");   // (sorted)
    CB_CHECK_EQ(b.imports_extra[1].module, "USER32");
    // a library is not a program
    built.library = false;
    Built c(dir.path() / "orig.dll", "pe");
    c.image = dir.path() / "built.dll";
    ModuleBuilder(services).check(c);
    CB_CHECK(!c.format_same);
});

CB_TEST("build.module.run_calls_each_code_export_in_the_build_and_in_the_original", [] {
    fs::ScopedTempDir dir("cb-module");
    mt_write(dir.path() / "orig.dll", Bytes(64, 1));
    mt_write(dir.path() / "built.dll", Bytes(64, 2));
    definitions::Interface original, built;
    original.exports = {mt_export(1, "Same", 0x100), mt_export(2, "Differs", 0x200), mt_export(3, std::nullopt, 0x300), mt_export(4, "NotBuilt", 0x400)};
    built.exports = {mt_export(1, "Same", 0x1100), mt_export(2, "Differs", 0x1200), mt_export(3, "ordinal_3", 0x1300)};
    Services services;
    services.interface_of = [&](const std::filesystem::path& p) { return p.filename() == "orig.dll" ? original : built; };
    std::vector<std::string> called;
    services.call_export = [&](const std::filesystem::path& module, std::string_view kind, const definitions::Export& e, const std::filesystem::path& beside) {
        CB_CHECK(beside == dir.path());
        called.push_back(std::format("{}:{}:{}", module.filename().string(), kind, e.ordinal));
        const bool mine = module.filename() == "built.dll";
        if (e.ordinal == 3) return CallOutcome{"truncated", mine ? 0x328 : 0};
        return CallOutcome{"ret", e.ordinal == 2 && mine ? std::optional<std::int64_t>(1) : std::optional<std::int64_t>(0)};
    };
    Built b(dir.path() / "orig.dll", "ne");
    b.image = dir.path() / "built.dll";
    ModuleBuilder(services).run(b);
    CB_CHECK_EQ(b.ran.size(), 3u);   // (NotBuilt is not in the build)
    CB_CHECK_EQ(b.ran[0].name, "Same");
    CB_CHECK(b.ran[0].same);
    CB_CHECK(!b.ran[1].same);        // the same end, another result
    CB_CHECK_EQ(b.ran[2].name, "@3");
    CB_CHECK(b.ran[2].same);         // both were cut off: what AX held there is no result
    CB_CHECK_EQ(called.size(), 6u);
    CB_CHECK_EQ(called[0], "built.dll:ne:1");
    CB_CHECK_EQ(called[1], "orig.dll:ne:1");
    CB_CHECK(b.report().find("Differs: gives ") != std::string::npos);   // (the report says which)
    // the limit
    Built c(dir.path() / "orig.dll", "ne");
    c.image = dir.path() / "built.dll";
    ModuleBuilder(services).run(c, 1);
    CB_CHECK_EQ(c.ran.size(), 1u);
});

CB_TEST("build.module.the_gate_runs_a_function_once_and_keeps_the_verdict", [] {
    fs::ScopedTempDir dir("cb-module");
    mt_write(dir.path() / "orig.dll", Bytes(64, 9));
    decompile::c_text::Module16 m;
    m.made = translate::l2::Made("orig.dll", "typedef int int2;\n");
    m.made.add("same", "int2 same() { return 1; }", 0x10000);
    m.made.add("differs", "int2 differs() { return 2; }", 0x10100);
    m.made.add("unsure", "int2 unsure() { return 3; }", 0x10200);
    MtMemoryCache cache;
    Services services;
    services.cache = &cache;
    int checked = 0;
    services.gate_check = [&](const std::filesystem::path&, const std::filesystem::path&, const std::vector<std::string>& names) {
        checked += static_cast<int>(names.size());
        std::vector<GateResult> out;
        for (const std::string& n : names) {
            out.push_back({n, n == "differs" ? GateResult::Verdict::Divergent : n == "unsure" ? GateResult::Verdict::Inconclusive : GateResult::Verdict::Same,
                           n == "differs" ? "returns 2, the original 1" : n == "unsure" ? "the checker failed: x" : "ran 1 of 2 instructions"});
        }
        return out;
    };
    const ModuleBuilder builder(services);
    const std::vector<std::string> names = {"same", "differs", "unsure"};
    CB_CHECK(!builder.gate_known(dir.path() / "orig.dll", m));   // (nothing recorded yet)
    std::vector<std::pair<std::string, std::string>> not_run;
    const auto first = builder.gate(dir.path() / "orig.dll", dir.path(), names, m, &not_run);
    CB_CHECK_EQ(checked, 3);
    CB_CHECK_EQ(first.size(), 1u);
    CB_CHECK_EQ(first.at("differs"), "returns 2, the original 1");
    CB_CHECK_EQ(not_run.size(), 1u);
    CB_CHECK_EQ(not_run[0].first, "unsure");
    // again: the two verdicts are kept (and the divergence comes back with its reason), only the one with none is run
    checked = 0;
    std::map<std::string, std::string> passed;
    const auto second = builder.gate(dir.path() / "orig.dll", dir.path(), names, m, &not_run, &passed);
    CB_CHECK_EQ(passed.size(), 1u);   // (what a kept verdict was given on is kept with it)
    CB_CHECK_EQ(passed.at("same"), "ran 1 of 2 instructions");
    CB_CHECK_EQ(checked, 1);
    CB_CHECK_EQ(second.at("differs"), "returns 2, the original 1");
    // the build records which functions it ran; with a verdict kept for each of them the module is built once
    const std::string kept = "same\ndiffers";
    cache.put("gate16_set", base::cache::key({fs::read_file(dir.path() / "orig.dll"), m.made.header()}),
              ByteView(reinterpret_cast<const std::uint8_t*>(kept.data()), kept.size()));
    const auto known = builder.gate_known(dir.path() / "orig.dll", m);
    CB_CHECK(known.has_value());
    CB_CHECK_EQ(known->size(), 1u);
    CB_CHECK_EQ(known->at("differs"), "returns 2, the original 1");
    // a changed text is a verdict to make again
    m.made.set_text("same", "int2 same() { return 4; }");
    CB_CHECK(!builder.gate_known(dir.path() / "orig.dll", m));
});

// A function whose C faults where the original does not is written with its far pointers volatile and run once more; the next build writes it so at once.
CB_TEST("build.module.a_round_that_changes_nothing_is_the_same_round", [] {
    BuildOptions now;
    now.gate = true;
    now.gated.emplace();
    now.gated->insert_or_assign("f", "differs");
    BuildOptions next = now;
    CB_CHECK(is_same_round(now, next));
    next.gated->insert_or_assign("f", "differs, said otherwise");
    CB_CHECK(is_same_round(now, next));
    next.gated->insert_or_assign("g", "differs");
    CB_CHECK(!is_same_round(now, next));
    next = now;
    next.late.insert("f and its text");
    CB_CHECK(!is_same_round(now, next));
    next = now;
    next.gate = false;
    CB_CHECK(!is_same_round(now, next));
});

CB_TEST("build.module.a_function_that_only_faults_has_its_far_pointers_loaded_late", [] {
    const std::string text = "int2 __stdcall16near f(a1,a2,a4)\nint2 a1;\nvoid __far *a2;\nint2 a4;\n{\n  uint2 uVar1;\n  int2 __far *piVar2;\n  \n  if (a1 == 0) {\n    return 0;\n  }\n"
                             "  piVar2 = (int2 __far *)a2;\n  return *piVar2 + (*(uint2 *)((char *)&a2 + 2)) + *((char __far *)MK_FP(a4, a1));\n}\n";
    const std::string late = "int2 __stdcall16near f(a1,a2,a4)\nint2 a1;\nvoid __far *a2;\nint2 a4;\n{\n  void __far * volatile a2_late = a2;\n  int2 volatile a4_late = a4;\n"
                             "  uint2 uVar1;\n  int2 __far * volatile piVar2;\n  \n  if (a1 == 0) {\n    return 0;\n  }\n"
                             "  piVar2 = (int2 __far *)a2_late;\n  return *piVar2 + (*(uint2 *)((char *)&a2_late + 2)) + *((char __far *)MK_FP(a4_late, a1));\n}\n";
    CB_CHECK_EQ(build::module::internal::late_pointers(text).value_or("none"), late);
    CB_CHECK(!build::module::internal::late_pointers("int2 g()\n{\n  int2 iVar1;\n\n  return 1;\n}\n"));
    decompile::c_text::Module16 m;
    m.made = translate::l2::Made("orig.dll", "typedef int int2;\n");
    m.made.add("f", text, 0x10000);
    m.made.add("g", text, 0x10100);
    decompile::c_text::Module16 next = m, without = m;
    MtMemoryCache cache;
    Services services;
    services.cache = &cache;
    const ModuleBuilder builder(services);
    OrderedMap<std::string, std::string> differ;
    differ.insert_or_assign("f", "args 1 2: ends: original ret, ours fault");
    differ.insert_or_assign("g", "returns 2, the original 1");
    std::set<std::string> marks;
    const std::vector<std::string> again = builder.load_late(m, differ, marks);
    CB_CHECK_EQ(marks.size(), 1u);
    CB_CHECK_EQ(again.size(), 1u);
    CB_CHECK_EQ(differ.size(), 1u);
    CB_CHECK_EQ(m.made.texts().at("f"), late);
    differ.insert_or_assign("f", "args 1 2: ends: original ret, ours fault");   // (it faults still: once is all)
    CB_CHECK(builder.load_late(m, differ, marks).empty());
    CB_CHECK_EQ(differ.size(), 2u);
    builder.written_late(next);
    CB_CHECK_EQ(next.made.texts().at("f"), late);
    CB_CHECK_EQ(next.made.texts().at("g"), text);
    // the next round of the same build does not need the cache
    const ModuleBuilder forgets{Services{}};
    forgets.written_late(without, marks);
    CB_CHECK_EQ(without.made.texts().at("f"), late);
    CB_CHECK_EQ(without.made.texts().at("g"), text);
});

CB_TEST("build.module.document32_places_each_function_by_its_address", [] {
    decompile::c_text::Compilable32 m;
    m.by_va = {{0x6E002000, "second"}, {0x6E001000, "first"}};
    Arena arena;
    ir::Node* doc = build::module::module_document32(arena, "lz32.dll", m);
    const std::vector<ir::Node*> units = translate::l2::units(doc);
    CB_CHECK_EQ(units.size(), 2u);
    const auto* first = ir::get<ir::MethodDecl>(units[0]);
    CB_CHECK(first != nullptr);
    CB_CHECK_EQ(first->name.value_or(""), "first");   // (ascending addresses, whatever order they were given in)
    CB_CHECK(units[0]->origin != nullptr);
    const auto* origin = std::get_if<ir::OriginVa>(units[0]->origin.get());
    CB_CHECK(origin != nullptr);
    CB_CHECK_EQ(origin->va, 0x6E001000u);
    CB_CHECK_EQ(origin->module, "lz32.dll");
});

CB_TEST("build.module.document16_holds_assembled_functions_as_fragments_that_share_their_file", [] {
    fs::ScopedTempDir dir("cb-module");
    fs::make_dirs(dir.path() / "asm");
    fs::write_text(dir.path() / "asm" / "run.asm", "CODE1 segment\nend\n");
    decompile::c_text::Module16 m;
    m.made = translate::l2::Made("user.exe", "");
    m.made.add("c_function", "int c_function() { return 0; }", 0x10000);
    m.made.add("asm_one", std::nullopt, 0x10010);
    m.made.add("asm_two", std::nullopt, 0x10030);
    m.where = {{0x10000, {1, 0}}, {0x10010, {1, 0x10}}, {0x10030, {1, 0x30}}};
    OrderedMap<std::string, std::string> assembled;
    assembled.insert_or_assign("asm_one", "written in assembly: x");
    assembled.insert_or_assign("asm_two", "its C does not compile: y");
    const std::map<std::string, std::string> stems = {{"asm_one", "asm/run"}, {"asm_two", "asm/run"}, {"c_function", "s01/f1"}};
    Arena arena;
    ir::Node* doc = build::module::module_document(arena, "user.exe", m, assembled, stems, dir.path(), {{1, 0x50}});
    const std::vector<ir::Node*> units = translate::l2::units(doc);
    CB_CHECK_EQ(units.size(), 3u);
    CB_CHECK(ir::get<ir::MethodDecl>(units[0]) != nullptr);
    const auto* one = ir::get<ir::MachineFragment>(units[1]);
    const auto* two = ir::get<ir::MachineFragment>(units[2]);
    CB_CHECK(one != nullptr && two != nullptr);
    CB_CHECK_EQ(one->length.value_or(0), 0x20u);        // up to the next function
    CB_CHECK_EQ(two->length.value_or(0), 0x20u);        // up to the segment's end
    CB_CHECK_EQ(one->assembly.value_or(""), "CODE1 segment\nend\n");   // the text is on the first
    CB_CHECK(!two->assembly.has_value());
    CB_CHECK_EQ(two->within.value_or(""), "asm_one");                    // and the second points at it
    const auto* origin = std::get_if<ir::OriginSegment>(units[1]->origin.get());
    CB_CHECK(origin != nullptr);
    CB_CHECK_EQ(origin->offset, 0x10);
});

CB_TEST("build.module.build_names_a_module_that_is_not_in_the_corpus", [] {
    Services services;
    services.retail = [](std::string_view) { return std::nullopt; };
    CB_CHECK_THROWS_AS(UsageError, ModuleBuilder(services).build("nothing.dll"));
});

CB_TEST("build.module.a_foreign_kind_is_refused", [] {
    fs::ScopedTempDir dir("cb-module");
    mt_write(dir.path() / "m.dll", Bytes(64, 1));
    Services services;
    services.retail = [&](std::string_view) { return std::optional<std::filesystem::path>(dir.path() / "m.dll"); };
    services.build_folder = [&](std::string_view name) { return dir.path() / "build" / std::string(name); };
    services.kind_of = [](const std::filesystem::path&) { return std::optional<std::string>("dos"); };
    CB_CHECK_THROWS_AS(UsageError, ModuleBuilder(services).build("m.dll"));   // a program that is not linked whole here
});

CB_TEST("build.module.two_programs_of_one_name_built_at_once_do_not_share_a_folder", [] {
    fs::ScopedTempDir dir("cb-module");
    std::filesystem::create_directories(dir.path() / "old");
    std::filesystem::create_directories(dir.path() / "new");
    mt_write(dir.path() / "old" / "link.exe", Bytes(64, 1));
    mt_write(dir.path() / "new" / "link.exe", Bytes(64, 2));
    Services services;
    services.retail = [&](std::string_view name) { return std::optional<std::filesystem::path>(dir.path() / std::string(name) / "link.exe"); };
    services.build_folder = [&](std::string_view name) { return dir.path() / "build" / std::string(name); };
    services.kind_of = [](const std::filesystem::path&) { return std::optional<std::string>("pe"); };
    std::vector<std::filesystem::path> folders;
    services.prepare = [&](const std::filesystem::path& m, const std::filesystem::path& work) {
        folders.push_back(work.parent_path());
        // (the other link.exe is built while this one is; nothing was made ready, so each ends in a usage error)
        if (m.parent_path().filename() == "old") CB_CHECK_THROWS_AS(UsageError, ModuleBuilder(services).build("new"));
        return Prepared{};
    };
    CB_CHECK_THROWS_AS(UsageError, ModuleBuilder(services).build("old"));
    CB_CHECK_EQ(folders.size(), std::size_t{2});
    CB_CHECK(folders[0] == dir.path() / "build" / "link.exe");
    CB_CHECK(folders[1] != folders[0]);
    CB_CHECK(folders[1].filename().string().starts_with("link.exe-"));
    CB_CHECK_THROWS_AS(UsageError, ModuleBuilder(services).build("new"));   // (alone, it has the folder of its name)
    CB_CHECK(folders.back() == folders[0]);
});

CB_TEST("build.module.build_many_gives_each_module_its_own_error", [] {
    fs::ScopedTempDir dir("cb-module");
    mt_write(dir.path() / "a.dll", Bytes(64, 1));
    mt_write(dir.path() / "b.dll", Bytes(64, 1));
    Services services;
    services.retail = [&](std::string_view name) -> std::optional<std::filesystem::path> {
        if (name == "gone.dll") return std::nullopt;
        return dir.path() / std::string(name);
    };
    services.build_folder = [&](std::string_view name) { return dir.path() / "build" / std::string(name); };
    services.kind_of = [](const std::filesystem::path& p) { return std::optional<std::string>(p.filename() == "a.dll" ? "dos" : "pe"); };
    services.workers = [] { return 1; };
    services.prepare = [](const std::filesystem::path& m, const std::filesystem::path&) -> Prepared { throw FormatError(m.filename().string(), 0, "cannot open for writing"); };
    const auto made = ModuleBuilder(services).build_many({"a.dll", "b.dll", "gone.dll"}, {}, false);
    CB_CHECK_EQ(made.size(), std::size_t{3});
    CB_CHECK_EQ(made[0].first, "a.dll");
    CB_CHECK(made[0].second.error.find("dos") != std::string::npos);        // a's own: a dos module is not linked whole
    CB_CHECK(made[1].second.error.find("cannot open for writing") != std::string::npos);   // b's own: its prepare failed
    CB_CHECK(made[1].second.error.find("dos") == std::string::npos);
    CB_CHECK(made[2].second.error.find("no module") != std::string::npos);   // the third is not in the corpus
    for (const auto& [name, b] : made) CB_CHECK(!b.linked());
});

CB_TEST("build.module.ax_only_handed_back_is_no_register_argument", [] {
    using namespace internal;
    // USER's LEFTRIGHTCLMPAINT: AX goes back as it came when the loop does not run
    CB_CHECK(ax_only_handed_back("\n  int2 in_AX;\n  for (; a2 < a1; a2 = a2 + 1) {\n    in_AX = sub_12_1FD8(0,a2);\n  }\n  return in_AX;\n}"));
    // sub_1_350D: DX:AX made a long, then only set and returned; sub_12_2111: AH carried through; sub_1_0FE9: two returns
    CB_CHECK(ax_only_handed_back("\n  WORD in_AX;\n  WORD in_DX;\n  LONG iVar1;\n  iVar1 = MAKELONG(in_AX,in_DX);\n  if (a1->f_e != 0) {\n    "
                                 "iVar1 = SENDMESSAGE(0,0,0,0xf,(int)a1);\n  }\n  return iVar1;\n}"));
    CB_CHECK(ax_only_handed_back("\n  int in_AX;\n  for (;p != 0;p = *p) {\n    in_AX = MAKEWORD((char)a1,(char)((WORD)in_AX >> 8));\n  }\n  return in_AX;\n}"));
    CB_CHECK(ax_only_handed_back("\n  int in_AX;\n  while( true ) {\n    if (p == 0) {\n      return in_AX;\n    }\n    in_AX = GDI_69(1);\n  }\n  return in_AX;\n}"));
    // AX passed on to a call, or made a value used elsewhere: an argument
    CB_CHECK(!ax_only_handed_back("\n  int in_AX;\n  in_AX = f(in_AX);\n  return in_AX;\n}"));
    CB_CHECK(!ax_only_handed_back("\n  WORD in_AX;\n  WORD in_DX;\n  LONG v;\n  v = MAKELONG(in_AX,in_DX);\n  g(v);\n  return v;\n}"));
    // AX read as a value: an argument
    CB_CHECK(!ax_only_handed_back("\n  int2 in_AX;\n  g = in_AX + 1;\n  return in_AX;\n}"));
    CB_CHECK(!ax_only_handed_back("\n  int2 in_AX;\n  if (in_AX == 0) return 1;\n  return 0;\n}"));
});

CB_TEST("build.module.leaves_ds_is_a_ds_load_that_nothing_puts_back", [] {
    using namespace internal;
    namespace desc = decompile::describe;
    const auto decode = [](const Bytes& code) { return desc::decode16(ByteView(code), 0, false); };
    // mov ds, [01C4h] / retf: DS is another segment for the caller
    CB_CHECK(leaves_ds(decode({0x8E, 0x1E, 0xC4, 0x01, 0xCB})));
    // mov ax, imm / mov ds, ax / retf
    const Bytes own = {0xB8, 0x00, 0x00, 0x8E, 0xD8, 0xCB};
    CB_CHECK(leaves_ds(decode(own)));                  // (the immediate is a selector the loader does not say is the module's)
    CB_CHECK(!leaves_ds(decode(own), {0}));            // (fixed to the module's own data segment: the caller has it already)
    // push ds / mov ax, imm / mov ds, ax / pop ds / retf: put back
    CB_CHECK(!leaves_ds(decode({0x1E, 0xB8, 0x00, 0x00, 0x8E, 0xD8, 0x1F, 0xCB})));
    // mov ax, imm(own) / mov ax, 5 / mov ds, ax: AX no longer the own data
    CB_CHECK(leaves_ds(decode({0xB8, 0x00, 0x00, 0xB8, 0x05, 0x00, 0x8E, 0xD8, 0xCB}), {0}));
    // mov dx, ds / mov ds, ax(from elsewhere) / mov ds, dx / retf: a copy taken and put back
    CB_CHECK(!leaves_ds(decode({0x8C, 0xDA, 0x8E, 0xD8, 0x8E, 0xDA, 0xCB})));
});

CB_TEST("build.module.ds_is_followed_along_the_ways_to_each_return", [] {
    using namespace internal;
    const auto on = [](const Bytes& code) { return leaves_ds_on_a_way(ByteView(code), 0); };
    // push ds / mov ds, ax / jmp cs:[bx+8] / nop / table 0Ch, 0Eh / pop ds / retf / nop / jmp back to it (USER's 1:5D4F: the table hid the `pop ds`)
    const Bytes table = {0x1E, 0x8E, 0xD8, 0x2E, 0xFF, 0xA7, 0x0A, 0x00, 0x90, 0x90, 0x0E, 0x00, 0x11, 0x00, 0x1F, 0xCB, 0x90, 0xEB, 0xFB};
    CB_CHECK(on(table).has_value() && !*on(table));
    // ... and one row of it returns without it
    const Bytes missed = {0x1E, 0x8E, 0xD8, 0x2E, 0xFF, 0xA7, 0x0A, 0x00, 0x90, 0x90, 0x0E, 0x00, 0x10, 0x00, 0x1F, 0xCB, 0xCB};
    CB_CHECK(on(missed).value_or(false));
    // mov ds, [01C4h] / retf; push ax / pop ds / ret; push ds / push ax / pop ds / pop ds / ret
    CB_CHECK(on({0x8E, 0x1E, 0xC4, 0x01, 0xCB}).value_or(false));
    CB_CHECK(on({0x50, 0x1F, 0xC3}).value_or(false));
    CB_CHECK(!on({0x1E, 0x50, 0x1F, 0x1F, 0xC3}).value_or(true));
    // mov ds, dx / push ss / pop ds / ret: a program's DS is its SS (DIALER's 4:218A)
    CB_CHECK(!on({0x8E, 0xDA, 0x16, 0x1F, 0xC3}).value_or(true));
    // push ds / mov ds, ax / ja 0Fh / jmp cs:[bx+0Bh] / table 11h, 11h / 0Fh: jmp 11h / pop ds / ret: the table ends where a jump goes to
    CB_CHECK(!on({0x1E, 0x8E, 0xD8, 0x77, 0x0A, 0x2E, 0xFF, 0xA7, 0x0B, 0x00, 0x90, 0x11, 0x00, 0x11, 0x00, 0xEB, 0x00, 0x1F, 0xC3}).value_or(true));
    // mov ax, ds / mov ds, ax / ret; the same with a call between, which may leave anything in AX
    CB_CHECK(!on({0x8C, 0xD8, 0x8E, 0xD8, 0xC3}).value_or(true));
    CB_CHECK(on({0x8C, 0xD8, 0xE8, 0x00, 0x00, 0x8E, 0xD8, 0xC3}).value_or(false));
    // jmp bx: nobody knows where to
    CB_CHECK(!on({0xFF, 0xE3}).has_value());
});

CB_TEST("build.module.a_call_with_another_segment_in_ds", [] {
    using namespace internal;
    const auto where = [](const Bytes& code) { return calls_on_another_ds(decompile::describe::decode16(ByteView(code), 0, false)); };
    // push ds / mov ax, ss / mov ds, ax / mov es, ax / push ax / call far [bp-6] / pop ds (USER's 8:2E2E)
    CB_CHECK_EQ(where({0x1E, 0x8C, 0xD0, 0x8E, 0xD8, 0x8E, 0xC0, 0x50, 0xFF, 0x5E, 0xFA, 0x1F, 0xC3}).value_or(0), 8u);
    // push ds / push ss / pop ds / call; lds si, [bp+4] / call
    CB_CHECK(where({0x1E, 0x16, 0x1F, 0xE8, 0x00, 0x00, 0x1F, 0xC3}).has_value());
    CB_CHECK(where({0xC5, 0x76, 0x04, 0xE8, 0x00, 0x00, 0xC3}).has_value());
    // mov ax, ss / mov ds, ax / je 2 / nop / jmp 3 / 2: nop / 3: call (its own: after a jump to the call)
    CB_CHECK_EQ(where({0x8C, 0xD0, 0x8E, 0xD8, 0x74, 0x03, 0x90, 0xEB, 0x01, 0x90, 0xE8, 0x00, 0x00, 0xC3}).value_or(0), 10u);
    // the module's own data, its DS put back before the call, or SS read for an argument: none
    CB_CHECK(!where({0xB8, 0x00, 0x00, 0x8E, 0xD8, 0xE8, 0x00, 0x00, 0xC3}).has_value());
    CB_CHECK(!where({0x1E, 0xC5, 0x76, 0x04, 0xA5, 0x1F, 0xE8, 0x00, 0x00, 0xC3}).has_value());
    CB_CHECK(!where({0x8C, 0xD0, 0x50, 0xE8, 0x00, 0x00, 0xC3}).has_value());
});

CB_TEST("build.module.a_call_through_a_pointer_with_arguments_in_registers", [] {
    using namespace internal;
    const auto where = [](const Bytes& code) { return loaded_for_a_call(decompile::describe::decode16(ByteView(code), 0, false)); };
    // mov ax, 3 / mov cx, [bp+8] / mov dx, [bp+6] / call far [0] (MOUSE.DRV's ENABLE); xor cx, cx / call far [0]
    CB_CHECK_EQ(where({0xB8, 0x03, 0x00, 0x8B, 0x4E, 0x08, 0x8B, 0x56, 0x06, 0xFF, 0x1E, 0x00, 0x00, 0xC3}).value_or(0), 9u);
    CB_CHECK(where({0x33, 0xC9, 0xFF, 0x1E, 0x00, 0x00, 0xC3}).has_value());
    // mov ax, 3 / push ax / call far [0]: an argument on the stack
    CB_CHECK(!where({0xB8, 0x03, 0x00, 0x50, 0xFF, 0x1E, 0x00, 0x00, 0xC3}).has_value());
    // mov ax, [2] / or ax, [0] / je / call far [0]: a test of the pointer
    CB_CHECK(!where({0xA1, 0x02, 0x00, 0x0B, 0x06, 0x00, 0x00, 0x74, 0x04, 0xFF, 0x1E, 0x00, 0x00, 0xC3}).has_value());
    // mov ax, 3 / call near / call far [0]; mov si, 3 / call far [0]; mov ax, 3 / call far es:[bx+4] (a method)
    CB_CHECK(!where({0xB8, 0x03, 0x00, 0xE8, 0x00, 0x00, 0xFF, 0x1E, 0x00, 0x00, 0xC3}).has_value());
    CB_CHECK(!where({0xBE, 0x03, 0x00, 0xFF, 0x1E, 0x00, 0x00, 0xC3}).has_value());
    CB_CHECK(!where({0xB8, 0x03, 0x00, 0x26, 0xFF, 0x5F, 0x04, 0xC3}).has_value());
});

CB_TEST("build.module.a_self_loading_modules_data_has_the_originals_room", [] {
    using namespace internal;
    const std::string map = "Group                           Address              Size\n\nDGROUP                          0004:0000            00002da6\n";
    CB_CHECK_EQ(data_past_its_room(map, 0x2d92), std::string("the data segment is 20 bytes longer than the original's, and the module cuts it there when it starts"));
    CB_CHECK_EQ(data_past_its_room(map, 0x2da6), std::string());
    CB_CHECK_EQ(data_past_its_room("no groups", 0), std::string());
});

CB_TEST("build.module.loads_own_ds_before_says_the_caller_had_its_own_data_in_ds_at_a_call", [] {
    using namespace internal;
    namespace desc = decompile::describe;
    // mov ax, imm(own) / mov ds, ax / call 0 / retf: the call is instruction 2
    const std::vector<desc::Insn> mine = desc::decode16(ByteView(Bytes{0xB8, 0x00, 0x00, 0x8E, 0xD8, 0xE8, 0x00, 0x00, 0xCB}), 0, false);
    CB_CHECK(loads_own_ds_before(mine, 2, {0}));
    CB_CHECK(!loads_own_ds_before(mine, 2, {}));      // (not said to be the module's own)
    CB_CHECK(!loads_own_ds_before(mine, 1, {0}));     // (not loaded yet)
    // mov ax, imm(own) / mov ax, 5 / mov ds, ax / call: AX was not the own data any more
    const std::vector<desc::Insn> other = desc::decode16(ByteView(Bytes{0xB8, 0x00, 0x00, 0xB8, 0x05, 0x00, 0x8E, 0xD8, 0xE8, 0x00, 0x00, 0xCB}), 0, false);
    CB_CHECK(!loads_own_ds_before(other, 4, {0}));
});

// The C of a function that gives another's offset beside its segment: a number left in it is the old place, however it is written.
CB_TEST("build.module.holds_offset_sees_a_number_in_hexadecimal_and_in_decimal", [] {
    CB_CHECK(holds_offset("  USER_10(a5,0x1f40,0);", 0x1F40));
    CB_CHECK(holds_offset("  USER_10(a5,8000,0);", 0x1F40));
    CB_CHECK(holds_offset("  USER_10(a5,8000U,0);", 0x1F40));
    CB_CHECK(holds_offset("  x = (int2)0x1f40u;", 0x1F40));
    CB_CHECK(holds_offset("  x = -30918;", 0x873A));
    CB_CHECK(holds_offset("  x = -0x78c6;", 0x873A));
    CB_CHECK(holds_offset("  p = (void __far *)0x68c31f40;", 0x1F40));
    CB_CHECK(!holds_offset("  p = (void __far *)&sub_20_1F40; y = a8000 + 0x1f4 + 80000 + x0x1f40;", 0x1F40));
    CB_CHECK(!holds_offset("  x = 0x80000;", 0x1F40));
});

CB_TEST("build.module.reads_original_frame_sees_a_local_named_by_the_originals_frame_not_an_argument", [] {
    // (SUWIN's sub_2_819E: GetProcAddress's pointer called through the selector at entry_sp - 6 + 2, the original's [bp-2])
    CB_CHECK(reads_original_frame("  (*((code __far *)MK_FP(*(WORD *)(((BYTE *)codebreaker_entry_sp() + (int)0xfffa) + 2), pcVar2)))();"));
    CB_CHECK(reads_original_frame("  (*((code __far *)MK_FP(*(uint2 *)(((uint1 *)codebreaker_entry_sp() + (int2)0xfffa) + 2), pcVar2)))();"));
    CB_CHECK(reads_original_frame("  x = *(int *)((BYTE *)codebreaker_entry_sp() + -0x2c);"));
    CB_CHECK(reads_original_frame("  p = (BYTE *)codebreaker_entry_sp() + iVar20 + -0x2a;"));
    CB_CHECK(reads_original_frame("  codebreaker_stack(int2 *, 0xffa6) = (int2 *)0x9c79;"));
    CB_CHECK(!reads_original_frame("  x = codebreaker_stack(int2, 0xa);\n  y = codebreaker_stack(int2, 0x8004a);"));
    CB_CHECK(!reads_original_frame("  x = *(int *)((BYTE *)codebreaker_entry_sp() + 2);"));            // (an argument)
    CB_CHECK(!reads_original_frame("  x = *(int *)((BYTE *)codebreaker_entry_sp() + (int)0x8);"));     // (one digit: positive)
    CB_CHECK(!reads_original_frame("  y = f(codebreaker_entry_sp() + 4, a + -1);"));                   // (the -1 is another argument's)
    CB_CHECK(!reads_original_frame("  z = g(-6);"));
});

CB_TEST("build.module.a_far_pointer_put_in_two_parameters_is_read_again", [] {
    // SUWIN's 4:3CBC: a2 and a3 are a far pointer, made anew from the one its callee returned
    const std::string head = "int2 __stdcall16near f(a1,a2,a3)\nint2 a1;\nint2 a2;\nint2 a3;\n{\n";
    CB_CHECK_EQ(second_halves_reloaded(head + "  (*(uint4 *)&a2) = g();\n  return *(char __far *)MK_FP(a3, 1);\n}"),
                "int2 __stdcall16near f(a1,a2,a3)\nint2 a1;\nint2 a2;\nvolatile int2 a3;\n{\n  (*(uint4 *)&a2) = g();\n  return *(char __far *)MK_FP(a3, 1);\n}");
    const std::string same = head + "  if ((*(uint4 *)&a2) == 0) return a3;\n}";   // (only read)
    CB_CHECK_EQ(second_halves_reloaded(same), same);
});

CB_TEST("build.module.a_drivers_service_is_asked_with_its_number_in_ax", [] {
    // NETDI's 10:0034
    const std::string c = "int2 __cdecl16near f()\n{\n  code __far *pcVar2;\n  pcVar2 = (code __far *)sub_10_0000(0x3b);\n  if (pcVar2 == 0) return 0;\n  return (*pcVar2)();\n}";
    const std::string asked = service_asked(c, 0x3B);
    CB_CHECK_EQ(asked, "int2 __cdecl16near f()\n{\n  code __far *pcVar2;\n  pcVar2 = (code __far *)sub_10_0000();\n  if (pcVar2 == 0) return 0;\n"
                       "  return (*(codebreaker_service __far *)pcVar2)(0x3b);\n}");
    CB_CHECK(frame_for_stack_reads(asked).find("codebreaker_framed") != std::string::npos);   // (the driver reads the arguments from the frame)
    CB_CHECK_EQ(service_asked("int2 f()\n{\n  return g();\n}", 1), "int2 f()\n{\n  return g();\n}");
});

CB_TEST("build.module.microsofts_64_bit_arithmetic_is_known_by_its_beginning", [] {
    // ADVAPI32's _aulldiv as C gave back the lower half of a quotient: its check of a signature never ended
    const Bytes aulldiv = {0x53, 0x56, 0x8B, 0x44, 0x24, 0x18, 0x0B, 0xC0, 0x75, 0x18, 0x8B, 0x4C, 0x24, 0x14, 0x8B, 0x44};
    const Bytes allshl = {0x80, 0xF9, 0x40, 0x73, 0x15, 0x80, 0xF9, 0x20, 0x73, 0x06, 0x0F, 0xA5, 0xC2};
    CB_CHECK(internal::long_arithmetic(ByteView(aulldiv)));
    CB_CHECK(internal::long_arithmetic(ByteView(allshl)));
    CB_CHECK(!internal::long_arithmetic(ByteView(aulldiv).subspan(1)));   // (from inside it)
    CB_CHECK(!internal::long_arithmetic(ByteView(aulldiv).first(13)));    // (cut off)
    CB_CHECK(!internal::long_arithmetic(std::nullopt));
});

CB_TEST("build.module.a_function_that_reads_its_callers_stack_has_a_frame", [] {
    // SUWIN's 1:1AFC: its fifth and sixth words, no other
    CB_CHECK_EQ(frame_for_stack_reads("int2 __cdecl16near f()\n{\n  return codebreaker_stack(int2, 0xa);\n}"),
                "int2 __cdecl16near f()\n{\n  volatile int2 codebreaker_framed = 0;\n  return codebreaker_stack(int2, 0xa);\n}");
    for (const std::string same : {std::string("int2 f()\n{\n  return 1;\n}"), std::string("int2 f(a1)\nint2 a1;\n{\n  return codebreaker_stack(int2, 0xa) + a1;\n}")})
        CB_CHECK_EQ(frame_for_stack_reads(same), same);
});

CB_TEST("build.module.read_segments_where_used_reads_ds_and_ss_at_each_use", [] {
    // Windows 1.01 WRITE: the class name's segment for CreateWindow, after a call that may move the data segment
    CB_CHECK_EQ(read_segments_where_used("{\n  int unaff_DS = codebreaker_ds();\n  f();\n  g(0x31a,unaff_DS);\n}"),
                "{\n  f();\n  g(0x31a,codebreaker_ds());\n}");
    CB_CHECK_EQ(read_segments_where_used("{\n  int2 unaff_DS = codebreaker_ds();\n  x = unaff_DS + 1;\n}"), "{\n  x = ((int2)codebreaker_ds()) + 1;\n}");
    CB_CHECK_EQ(read_segments_where_used("{\n  WORD unaff_SS = codebreaker_ss();\n  h(MK_FP(unaff_SS, 4));\n}"),
                "{\n  h(MK_FP(codebreaker_ss(), 4));\n}");
    // another value put in it, or its address taken: as it was
    for (const std::string same : {std::string("{\n  int unaff_DS = codebreaker_ds();\n  unaff_DS = 0;\n  g(unaff_DS);\n}"),
                                   std::string("{\n  int unaff_DS = codebreaker_ds();\n  p(&unaff_DS);\n}"),
                                   std::string("{\n  int unaff_DS = codebreaker_ds();\n  unaff_DS += 2;\n}")})
        CB_CHECK_EQ(read_segments_where_used(same), same);
    CB_CHECK_EQ(read_segments_where_used("{\n  int x = unaff_DS == 3;\n}"), "{\n  int x = unaff_DS == 3;\n}");
});

CB_TEST("build.module.c_that_names_a_place_past_its_own_array", [] {
    namespace internal = cb::build::module::internal;
    const std::string head = "int f()\n{\n  BYTE axStackY_96 [128];\n  int i;\n";
    CB_CHECK_EQ(internal::past_its_array(head + "  g((int)(axStackY_96 + 0x90));\n}\n"), "axStackY_96 + 0x90");
    CB_CHECK_EQ(internal::past_its_array("int2 f()\n{\n  xunknown1 axStackY_96 [128];\n  g((int2)(axStackY_96 + 0x90));\n}\n"), "axStackY_96 + 0x90");
    CB_CHECK_EQ(internal::past_its_array(head + "  g((int)(axStackY_96 + 0x80));\n}\n"), "");      // (its end is a place of its own)
    CB_CHECK_EQ(internal::past_its_array(head + "  g((int)(frame.axStackY_96 + 0x90));\n}\n"), "");   // a member of a frame
});

CB_TEST("build.module.ds_kept_in_the_frame_and_put_back_is_not_left_changed", [] {
    const auto leaves = [](const Bytes& code) { return cb::build::module::internal::leaves_ds(decompile::describe::decode16(ByteView(code), 0, true)); };
    CB_CHECK(!leaves({0x8C, 0x5E, 0xF8, 0x8E, 0xD9, 0x8E, 0x5E, 0xF8, 0xC3}));   // mov [bp-8], ds / mov ds, cx / mov ds, [bp-8] / ret (NETDI's 27:03EC)
    CB_CHECK(leaves({0x8C, 0x5E, 0xF8, 0x8E, 0xD9, 0x8E, 0x5E, 0xF6, 0xC3}));    // another place's word
    CB_CHECK(!leaves({0x1E, 0x8E, 0xD9, 0x1F, 0xC3, 0x8E, 0xD9}));               // push ds / mov ds, cx / pop ds / ret, and what lies after it
    CB_CHECK(leaves({0x8E, 0xD8, 0xC3}));                                        // mov ds, ax / ret (USER's 1:222B)
});

// (MSRATING's table of imports lies in its data: the slot of GetSystemDirectoryA is the linker's, never the copy of the section with Microsoft's addresses)
CB_TEST("build.module.an_import_slot_in_a_carried_section_is_the_linkers", [] {
    std::vector<formats::pe::Import> imports(3);
    imports[0].dll = "KERNEL32.dll"; imports[0].name = "GetSystemDirectoryA"; imports[0].slot_va = 0x7d75b0a4;
    imports[1].dll = "KERNEL32.dll"; imports[1].name = "GetVersion"; imports[1].slot_va = 0x7d75b0ac;
    imports[2].dll = "mfc30.dll"; imports[2].name = "#12"; imports[2].slot_va = 0x7d75b0b0;
    const internal::ImportSlots s = internal::name_import_slots(
        "#define iRam7d75b0a4 (*(int4 *)0x7d75b0a4)\n#define iRam7d75b0b0 (*(int4 *)0x7d75b0b0)\n#define iRam7d75b0b4 (*(int4 *)0x7d75b0b4)\n", imports);
    CB_CHECK_EQ(s.declarations, std::string("extern int _imp__codebreaker_slot_0;\nextern int _imp__codebreaker_slot_1;\n"));
    CB_CHECK_EQ(s.linker_lines.size(), std::size_t(2));
    CB_CHECK_EQ(s.linker_lines[0], std::string("import '_codebreaker_slot_0' 'KERNEL32'.'GetSystemDirectoryA'"));
    CB_CHECK_EQ(s.linker_lines[1], std::string("import '_codebreaker_slot_1' 'MFC30'.12"));
    decompile::data::Data d;
    d.parts = {{"codebreaker_data_2", 0x7d75b000, 0x1000, 2}};
    const std::string text = decompile::data::relocate_header(s.header, d).text;
    CB_CHECK(text.find("iRam7d75b0a4 (*(int4 *)&_imp__codebreaker_slot_0)") != std::string::npos);
    CB_CHECK(text.find("iRam7d75b0b4 (*(int4 *)((char *)&codebreaker_data_2 + 0xb4))") != std::string::npos);
});
