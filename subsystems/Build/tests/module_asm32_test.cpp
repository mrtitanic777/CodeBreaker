// A 32-bit module's functions linked as their own instructions (module_asm32.cpp): cut out of the module's listing, every place they name given
// by the symbol that has it in the build.
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "build/module.hpp"
#include "build/module_internal.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

namespace {

using cb::build::module::Assembly32;
using cb::build::module::internal::Pieces32;
using Symbol = std::function<std::optional<std::string>(std::uint64_t)>;

// 1000: calls 1020, calls through the table at 2000, jumps on a table of its own at 1010. 1020: goes on into 1030. 1030: ends. 1040: a text, then code.
Assembly32 listing() {
    Assembly32 a;
    const auto label = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, true, text}); };
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, false, text}); };
    label(0x1000, "L1000:");
    line(0x1000, "    call L1020");
    line(0x1000, "    call dword [D2000]");
    line(0x1000, "    jmp dword [eax*4 + D1010]");
    label(0x1010, "D1010:");
    line(0x1010, "    dd L1018");
    label(0x1018, "L1018:");
    line(0x1018, "    call dword [__imp_??3@YAXPAX@Z]");
    line(0x1018, "    ret");
    label(0x1020, "L1020:");
    line(0x1020, "    inc eax");
    label(0x1030, "L1030:");
    line(0x1030, "    ret");
    label(0x1040, "D1040:");
    line(0x1040, "            db   'text'");
    line(0x1040, "            db   000h");
    label(0x1045, "L1045:");
    line(0x1045, "    ret");
    a.imports["__imp_??3@YAXPAX@Z"] = {"MSVCRT20", "??3@YAXPAX@Z"};
    return a;
}

Pieces32 pieces() {
    return Pieces32(listing(), {0x1000, 0x1020, 0x1030, 0x1045}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
}

const Symbol kFunction = [](std::uint64_t at) -> std::optional<std::string> {
    if (at == 0x1020) return "_other@4";
    return std::nullopt;
};
const Symbol kData = [](std::uint64_t at) -> std::optional<std::string> {
    if (at >= 0x2000 && at < 0x2100) return std::format("_data+0x{:x}", at - 0x2000);
    return std::nullopt;
};

bool has(const std::string& text, std::string_view what) { return text.find(what) != std::string::npos; }

}  // namespace

CB_TEST("build.module_asm32.a_call_goes_by_symbol_and_a_call_through_a_table_reads_the_carried_data", [] {
    const Pieces32::Object o = pieces().write({{0x1000, "_first@0"}}, {}, kFunction, kData);
    CB_CHECK(o.refused.empty());
    CB_CHECK(has(o.source, "global _first@0"));
    CB_CHECK(has(o.source, "extern _other@4"));
    CB_CHECK(has(o.source, "call _other@4"));
    CB_CHECK(has(o.source, "call dword [(_data+0x0)]"));   // (not the instruction's old bytes: `call [table]` goes to no place it names)
    CB_CHECK(has(o.source, "dd L1018"));                    // (its own cases move with it)
    CB_CHECK(!o.symbols.contains(0x1020));
    CB_CHECK_EQ(o.link.size(), 1u);                         // (a C++ name is one word: its slot was named and never made)
    CB_CHECK(has(o.source, "call dword [__imp__codebreaker_import_0]"));   // (the slot itself: it may be a variable's)
});

CB_TEST("build.module_asm32.a_table_in_front_of_the_first_function_is_data_though_it_reads_as_code", [] {
    Assembly32 a;
    a.lines.push_back({0x2010, 0, true, "L2010:"});   // (HLINK's list of characters, in front of its code)
    a.lines.push_back({0x2010, 0, false, "    add byte [ecx], 0x1a"});
    a.lines.push_back({0x3000, 0, true, "L3000:"});
    a.lines.push_back({0x3000, 0, false, "    mov edi, L2010"});
    a.lines.push_back({0x3005, 0, false, "    ret"});
    const Pieces32 p(std::move(a), {0x3000}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    CB_CHECK(!p.holder(0x2010));
    const Pieces32::Object o = p.write({{0x3000, "_first@0"}}, {}, kFunction, kData);
    CB_CHECK(o.refused.empty());
    CB_CHECK(has(o.source, "mov edi, (_data+0x10)"));
});

CB_TEST("build.module_asm32.a_function_that_goes_on_into_the_next_brings_it", [] {
    const Pieces32::Object o = pieces().write({{0x1020, "_other@4"}}, {}, kFunction, kData);
    CB_CHECK(o.symbols.contains(0x1020));
    const std::size_t inc = o.source.find("inc eax"), ret = o.source.find("    ret", inc);   // (nothing names it: no symbol, its instructions follow)
    CB_CHECK(inc != std::string::npos && ret != std::string::npos);
});

CB_TEST("build.module_asm32.a_place_inside_that_the_data_points_at_is_public", [] {
    const Pieces32::Object o = pieces().write({{0x1000, "_first@0"}}, {0x1018}, kFunction, kData);
    CB_CHECK(has(o.source, "global _codebreaker_at_1018"));
});

CB_TEST("build.module_asm32.tables_and_texts_are_told_from_instructions", [] {
    const Pieces32 p = pieces();
    CB_CHECK(p.in_table(0x1010));
    CB_CHECK(!p.in_table(0x1018));
    CB_CHECK(p.in_table(0x1040));
    CB_CHECK(p.code_after_data() == (std::vector<std::uint64_t>{0x1018, 0x1045}));
    CB_CHECK_EQ(p.holder(0x1018).value_or(0), std::uint64_t{0x1000});
    const Pieces32::Uses uses = p.uses(0x1000);
    CB_CHECK(uses.branches.contains(0x1020));
    CB_CHECK(uses.data.contains(0x2000) && !uses.branches.contains(0x2000));
});

// `[table - one element + ecx]`: the table is the first of the data, the place one no section reaches.
CB_TEST("build.module_asm32.a_place_before_a_table_is_said_from_the_table", [] {
    Assembly32 a;
    a.lines.push_back({0x1000, 0, true, "L1000:"});
    a.lines.push_back({0x1000, 0, false, "    lea eax, [ecx + D1ffc]"});
    a.lines.push_back({0x1000, 0, false, "    ret"});
    const Pieces32 one(a, {0x1000}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    const Pieces32::Object o = one.write({{0x1000, "_f"}}, {}, kFunction, [](std::uint64_t at) -> std::optional<std::string> {
        return at == 0x1ffc ? std::optional<std::string>("_data-0x4") : std::nullopt;
    });
    CB_CHECK(o.refused.empty());
    CB_CHECK(has(o.source, "[ecx + (_data-0x4)]"));
    CB_CHECK(has(o.source, "extern _data\n"));
});

// KERNEL32: `call` into the data, where `int 20h` and a number ask a driver; and a text that reads as a call into the data.
CB_TEST("build.module_asm32.a_call_of_a_service_kept_in_the_data_goes_to_the_symbol", [] {
    Assembly32 a;
    a.lines.push_back({0x1000, 0, true, "L1000:"});
    a.lines.push_back({0x1000, 0, false, "    call D2010"});
    a.lines.push_back({0x1005, 0, true, "L1005:"});
    a.lines.push_back({0x1005, 0, false, "    call D2020"});
    a.lines.push_back({0x100a, 0, true, "L100a:"});
    a.lines.push_back({0x100a, 0, false, "    ret"});
    static const cb::Bytes kService{0xCD, 0x20, 0x03, 0x80, 0x2A, 0x00}, kOther{0xE8, 1, 2, 3, 4, 5};
    const Pieces32 one(a, {0x1000}, [](std::uint64_t at, std::uint64_t n) { return std::optional(cb::ByteView(at == 0x2010 ? kService : kOther).first(n)); });
    const Pieces32::Object o = one.write({{0x1000, "_f"}}, {}, kFunction, kData);
    CB_CHECK(o.refused.empty());
    CB_CHECK(has(o.source, "    call (_data+0x10)\n"));
    CB_CHECK(has(o.source, "    db 0xe8,0x01,0x02,0x03,0x04\n"));
});

// CS3KIT opened its own file with two of the four arguments.
CB_TEST("build.module_asm32.a_call_with_fewer_arguments_than_the_module_gives_is_seen", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    call L1020");
    line(0x1005, "L1005:");
    line(0x1005, "    add esp, 0x10");
    line(0x1008, "L1008:");
    line(0x1008, "    call L1020");
    line(0x100d, "    add esp, 0x18");
    line(0x1010, "    call L1030");
    line(0x1015, "    pop ecx");
    line(0x1016, "    call L1040");
    line(0x101b, "    ret");
    const Pieces32 p(a, {0x1000, 0x1020, 0x1030, 0x1040}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    CB_CHECK(p.uses(0x1000).cleaned == (std::map<std::uint64_t, std::uint32_t>{{0x1020, 4}, {0x1030, 1}}));
    using cb::build::module::internal::gives_fewer_than;
    const std::string_view text = "int f(int a)\n{\n  g(a,h(1,2),\",(\",')');\n  my_g();\n  k( );\n}\n";
    CB_CHECK(!gives_fewer_than(text, "g", 4));
    CB_CHECK(gives_fewer_than(text, "g", 5));
    CB_CHECK(!gives_fewer_than(text, "h", 2));
    CB_CHECK(gives_fewer_than(text, "h", 3));
    CB_CHECK(gives_fewer_than(text, "k", 1));
    CB_CHECK(!gives_fewer_than(text, "f", 9));
});

// OLEAUT32 grew into OLE32's place, and Imaging crashed once another program had loaded the two the other way round.
CB_TEST("build.module_asm32.a_library_that_outgrows_its_place_gets_another", [] {
    using cb::build::module::internal::another_place;
    using cb::build::module::internal::Room;
    const Room oleaut{0x7fee0000, 0x79000};
    const std::vector<Room> others = {{0x7ff60000, 0x88000}, {0x7fec0000, 0x20000}, {0xbfe80000, 0x10000}, {0xbfec0000, 0x8000}, {0xbff30000, 0x20000}};
    CB_CHECK(!another_place(oleaut, 0x80000, others, 3));
    CB_CHECK(another_place(oleaut, 0x87000, others, 3) == std::uint64_t{0x20600000});
    CB_CHECK(!another_place(Room{0x7ff50000, 0x20000}, 0x30000, others, 3));   // (they met in the original too)
    // shared memory: below; and COMCTL32 and ADVAPI32, each built with the original of the other beside it, do not meet where they go
    const Room comctl{0xbfed0000, 0x5f000}, advapi{0xbfec0000, 0xe000}, gdi{0xbff30000, 0x25000}, imm{0xbfe60000, 0x6000}, ole{0xbfe80000, 0x7000};
    const auto c = another_place(comctl, 0x68000, {advapi, gdi, imm, ole}, 3), a = another_place(advapi, 0x11000, {comctl, gdi, imm, ole}, 1);
    CB_CHECK(c && a && *c < comctl.base && *a < advapi.base);
    CB_CHECK(*c + 0x68000 <= *a || *a + 0x11000 <= *c);
    for (const Room& o : {gdi, imm, ole}) CB_CHECK((*c + 0x68000 <= o.base || o.base + o.size <= *c) && (*a + 0x11000 <= o.base || o.base + o.size <= *a));
});

// KERNEL32 is the one file of Windows 95 without relocations (characteristics 210Fh); every other library has them (A18Eh, 210Eh).
CB_TEST("build.module_asm32.a_file_linked_fixed_is_told_by_its_header", [] {
    using cb::build::module::internal::is_linked_fixed;
    CB_CHECK(is_linked_fixed(0x210F) && is_linked_fixed(0x0103));
    CB_CHECK(!is_linked_fixed(0xA18E) && !is_linked_fixed(0x210E));
});

// MCM exports variables from the middle of its data, which have no symbol there.
CB_TEST("build.module_asm32.an_export_in_the_middle_of_an_object_is_moved_to_its_place", [] {
    const cb::fs::ScopedTempDir temp("exports");
    const std::filesystem::path file = temp.path() / "lz32.dll";
    std::filesystem::copy_file(cb::testing::data_path("formats/testdata/lz32.dll"), file);
    const std::vector<cb::formats::pe::Export> before = cb::formats::pe::Image::open(file).exports();
    CB_CHECK(before.size() > 2);
    cb::build::module::internal::move_exports(file, {{static_cast<std::uint32_t>(before[1].ordinal), 0x24}, {60000, 4}});
    const std::vector<cb::formats::pe::Export> after = cb::formats::pe::Image::open(file).exports();
    CB_CHECK_EQ(after.size(), before.size());
    for (std::size_t i = 0; i < before.size(); ++i) CB_CHECK_EQ(after[i].rva, before[i].rva + (before[i].ordinal == before[1].ordinal ? 0x24 : 0));
});

// KERNEL32 looks for its section _INIT and gives its memory back.
CB_TEST("build.module_asm32.a_section_the_module_looks_for_keeps_its_name", [] {
    const Pieces32::Object o = pieces().write({{0x1000, "_first@0"}, {0x1020, "_other@4"}}, {}, kFunction, kData, Pieces32::Section{"_INIT", 0x1020, 0x1040});
    const std::size_t at = o.source.find("group _INIT _INIT_TEXT\nsegment _INIT_TEXT use32 class=CODE");
    CB_CHECK(at != std::string::npos);
    CB_CHECK(o.source.find("_first@0:") < at);
    CB_CHECK(o.source.find("_other@4:") > at);
    CB_CHECK(!has(pieces().write({{0x1000, "_first@0"}}, {}, kFunction, kData).source, "group"));
});

CB_TEST("build.module_asm32.what_is_given_in_ecx_since_the_call_before_is_known", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    call dword [__imp_first]");
    line(0x1000, "    call dword [__imp_Beep]");
    line(0x1000, "    mov ecx, D2000");
    line(0x1000, "    call L1020");
    line(0x1000, "    push ecx");
    line(0x1000, "    call dword [__imp_Beep]");
    line(0x1000, "    lea ecx, [ebp - 4]");
    line(0x1000, "    jmp dword [__imp_#12]");
    line(0x1020, "L1020:");
    line(0x1020, "    ret");
    const Pieces32 p(a, {0x1000, 0x1020}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    const Pieces32::Uses uses = p.uses(0x1000);
    CB_CHECK(uses.given_to == (std::set<std::uint64_t>{0x1020}));
    CB_CHECK(uses.given.contains("__imp_first"));
    CB_CHECK_EQ(uses.given.size(), 2u);
    CB_CHECK(!uses.given.contains("__imp_Beep"));
    CB_CHECK(!uses.segments);
});

CB_TEST("build.module_asm32.what_goes_through_a_segment_register_is_known", [] {
    const auto segments = [](const std::vector<std::string>& lines) {
        Assembly32 a;
        a.lines.push_back({0x1000, 0, true, "L1000:"});
        for (const std::string& line : lines) a.lines.push_back({0x1000, 0, false, "    " + line});
        return Pieces32(a, {0x1000}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); }).uses(0x1000).segments;
    };
    CB_CHECK(segments({"mov es, word [0xbffbfa24]", "mov [es:ebx], eax", "ret"}));
    CB_CHECK(segments({"les ebx, [ebp + 8]", "ret"}));
    CB_CHECK(segments({"mov gs, word [fs:0xc]", "mov ax, word [gs:0x1c]", "ret"}));   // KERNEL32's sub_001ADC
    CB_CHECK(segments({"mov gs, ecx", "ret"}));
    CB_CHECK(segments({"mov al, byte [es:edi]", "ret"}));   // handed on by its caller
    CB_CHECK(segments({"mov eax, [ss:esi]", "ret"}));       // KERNEL32's sub_0395C4
    CB_CHECK(segments({"db 0x65,0x8b,0x01    ; mov eax, dword ptr gs:[ecx]", "ret"}));
    CB_CHECK(segments({"db 0x26,0x8b,0x07    ; mov eax, dword ptr es:[edi]", "ret"}));
    CB_CHECK(segments({"db 0xf3,0x65,0xa5    ; rep movsd dword ptr es:[edi], dword ptr gs:[esi]", "ret"}));
    CB_CHECK(segments({"push eax", "pop es", "ret"}));
    CB_CHECK(segments({"push es", "push eax", "pop es", "stosd", "pop es", "ret"}));
    CB_CHECK(segments({"pop ds", "ret"}));   // what its caller pushed
    // what leaves every segment flat
    CB_CHECK(!segments({"push es", "push edi", "push ds", "pop es", "rep movsd", "pop edi", "pop es", "ret"}));   // COMCTL32's sub_00CCD2
    CB_CHECK(!segments({"db 0xf3,0xa5    ; rep movsd dword ptr es:[edi], dword ptr [esi]", "ret"}));
    CB_CHECK(!segments({"db 0x2e,0xff,0x24,0x8d    ; jmp dword ptr cs:[ecx*4 + 0x1000]", "ret"}));
    CB_CHECK(!segments({"mov eax, [fs:0]", "mov ecx, [ebp + 8]", "pop esi", "ret"}));   // (an exception frame, which is asked for by itself)
});

CB_TEST("build.module_asm32.instructions_an_address_is_taken_of_stay_instructions", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    push dword L1024");
    line(0x1005, "    ret");
    line(0x1020, "L1020:");
    line(0x1020, "    ret");
    line(0x1024, "L1024:");
    line(0x1024, "    ret");
    const Pieces32 p(a, {0x1000, 0x1020}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    CB_CHECK(p.code(0x1024));
    CB_CHECK(!Pieces32(a, {0x1020}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); }).code(0x1000));   // (no function has it)
    // (a data object laid over the place is not what the push names)
    const auto made = p.write({{0x1000, "_first"}}, {}, [](std::uint64_t) { return std::optional<std::string>(); }, [](std::uint64_t) { return std::optional<std::string>("_data+0x4"); });
    CB_CHECK((made.source.find("push dword L1024") != std::string::npos));
    CB_CHECK((made.source.find("L1024:") != std::string::npos));
    CB_CHECK(!(made.source.find("_data") != std::string::npos));
});

CB_TEST("build.module_asm32.what_is_pushed_for_a_call_is_told_from_a_register_saved", [] {
    Assembly32 a;
    a.lines.push_back({0x1000, 0, true, "L1000:"});
    for (const char* l : {"    push esi", "    push edi", "    call dword [__imp_GetLastError]", "    push eax", "    push esi", "    call L2000", "    call L3000", "    push edi", "    call dword [__imp_wcscpy]"})
        a.lines.push_back({0x1000, 0, false, l});
    const auto uses = Pieces32(a, {0x1000}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); }).uses(0x1000);
    CB_CHECK(uses.pushed == (std::set<std::string>{"__imp_wcscpy"}));
    CB_CHECK(uses.pushed_to == (std::set<std::uint64_t>{0x2000}));
});

CB_TEST("build.module_asm32.an_imports_stub_is_of_its_own_import_alone", [] {
    Assembly32 a;
    a.lines = {{0x1000, 0, true, "L1000:"}, {0x1000, 0, false, "    jmp dword [__imp_first]"}, {0x1006, 0, true, "L1006:"}, {0x1006, 0, false, "    jmp dword [__imp_second]"}};
    const auto uses = Pieces32(a, {0x1000}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); }).uses(0x1000);
    CB_CHECK(uses.stub);
    CB_CHECK(uses.imports == (std::set<std::string>{"__imp_first"}));
});

// OLECLI32's exports load the address of the 16-bit function into EAX and go on into their common part: as C calls they lost it, and Object Packager crashed.
CB_TEST("build.module_asm32.a_value_handed_on_in_eax_is_seen", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    mov eax, dword [D2000]");
    line(0x1005, "L1005:");
    line(0x1005, "    jmp near L1030");
    line(0x1010, "L1010:");
    line(0x1010, "    mov eax, dword [D2004]");
    line(0x1015, "L1015:");
    line(0x1015, "    push ebp");
    line(0x1020, "L1020:");
    line(0x1020, "    mov eax, 1");
    line(0x1025, "L1025:");
    line(0x1025, "    ret");
    line(0x1030, "L1030:");
    line(0x1030, "    ret");
    const Pieces32 p(a, {0x1000, 0x1010, 0x1015, 0x1020, 0x1030}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    CB_CHECK(p.uses(0x1000).hands_eax == (std::set<std::uint64_t>{0x1030}));
    CB_CHECK(p.uses(0x1010).hands_eax == (std::set<std::uint64_t>{0x1015}));
    CB_CHECK(p.uses(0x1020).hands_eax.empty());
});

// USER32's calls of 16-bit services: each puts its number in CL and goes on into their common part. 1000 (DestroyCursor) goes there by a piece that stands
// among the others, 1020 by a jump, 1026 runs on into it. 1040 and 1050 hand nothing on: an address, and a number for a piece of its own.
CB_TEST("build.module_asm32.a_number_handed_on_in_cl_is_seen", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    push 4");
    line(0x1002, "    jmp near L1022");
    line(0x1020, "L1020:");
    line(0x1020, "    mov cl, 0x67");
    line(0x1021, "    jmp near L1030");
    line(0x1022, "L1022:");
    line(0x1022, "    mov cl, 0x47");
    line(0x1024, "    jmp near L1030");
    line(0x1026, "L1026:");
    line(0x1026, "    mov cl, 0x3c");
    line(0x1030, "L1030:");
    line(0x1030, "    push ebp");
    line(0x1031, "    ret 8");
    line(0x1040, "L1040:");
    line(0x1040, "    mov ecx, D2000");
    line(0x1045, "    jmp near L1030");
    line(0x1050, "L1050:");
    line(0x1050, "    mov ecx, 5");
    line(0x1055, "    jmp near L1068");
    line(0x1060, "L1060:");
    line(0x1060, "    mov dx, 0x10");
    line(0x1064, "    jmp short L1070");
    line(0x1068, "L1068:");
    line(0x1068, "    ret");
    line(0x1070, "L1070:");
    line(0x1070, "    ret");
    const Pieces32 p(a, {0x1000, 0x1020, 0x1026, 0x1030, 0x1040, 0x1050, 0x1060, 0x1070}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    const std::map<std::uint64_t, char> common{{0x1030, 'c'}};
    CB_CHECK(p.uses(0x1000).hands_number == common);
    CB_CHECK(p.uses(0x1020).hands_number == common);
    CB_CHECK(p.uses(0x1026).hands_number == common);
    CB_CHECK(p.uses(0x1040).hands_number.empty());
    CB_CHECK(p.uses(0x1050).hands_number.empty());
    CB_CHECK(p.uses(0x1060).hands_number == (std::map<std::uint64_t, char>{{0x1070, 'd'}}));
    // (a function declared to take that register has the number as an argument: WMSUI32's)
    const std::string_view header = "int4 f(int4 a);\n#pragma aux f \"_*\" parm routine [ecx] value [eax] modify [eax ecx edx];\n#pragma aux g \"*_\" parm routine [ecx] [edx] value [eax];\n";
    CB_CHECK(cb::build::module::internal::takes_register(header, "f", "[ecx]"));
    CB_CHECK(!cb::build::module::internal::takes_register(header, "f", "[edx]"));
    CB_CHECK(cb::build::module::internal::takes_register(header, "g", "[edx]"));
    CB_CHECK(!cb::build::module::internal::takes_register(header, "h", "[ecx]"));
});

// KERNEL32's own 64-bit product, and the function that keeps both its halves.
CB_TEST("build.module_asm32.a_function_whose_edx_the_caller_reads_is_seen", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    call L1030");
    line(0x1005, "    mov ecx, dword [ebp + 0xc]");
    line(0x1008, "    mov dword [ecx + 0x4], edx");
    line(0x100b, "    call L1040");
    line(0x1010, "    xor edx, edx");
    line(0x1012, "    push edx");
    line(0x1013, "    call L1040");
    line(0x1018, "    cdq");
    line(0x1019, "    push edx");
    line(0x101a, "    call L1040");
    line(0x101f, "    mov dl, byte [eax]");
    line(0x1021, "    ret");
    line(0x1030, "L1030:");
    line(0x1030, "    call L1050");
    line(0x1035, "    ret");
    line(0x1040, "L1040:");
    line(0x1040, "    call L1050");
    line(0x1045, "    imul dword [esp + 0x8]");
    line(0x1049, "    jmp near L1000");
    line(0x1050, "L1050:");
    line(0x1050, "    call L1040");
    line(0x1055, "    mov edx, dword [edx + 0x4]");
    line(0x1058, "    ret");
    const Pieces32 p(a, {0x1000, 0x1030, 0x1040, 0x1050}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    CB_CHECK(p.uses(0x1000).wide == (std::set<std::uint64_t>{0x1030}));
    CB_CHECK(p.uses(0x1000).passes.empty());
    CB_CHECK(p.uses(0x1030).passes == (std::set<std::uint64_t>{0x1050}));
    CB_CHECK(p.uses(0x1040).wide.empty());
    CB_CHECK(p.uses(0x1040).passes == (std::set<std::uint64_t>{0x1000}));
    CB_CHECK(p.uses(0x1050).wide == (std::set<std::uint64_t>{0x1040}));
});

// KERNEL32's sub_0046F4, whose C tested its own number in place of what the called function found.
CB_TEST("build.module_asm32.a_function_that_goes_by_a_calls_flags_is_seen", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    call L1020");
    line(0x1005, "    mov ecx, dword [ebp + 0x14]");
    line(0x1008, "    jz short L100c");
    line(0x100a, "    xor eax, eax");
    line(0x100c, "L100c:");
    line(0x100c, "    ret");
    line(0x1010, "L1010:");
    line(0x1010, "    call L1000");
    line(0x1015, "    or eax, eax");
    line(0x1017, "    jz short L1019");
    line(0x1019, "L1019:");
    line(0x1019, "    call L1000");
    line(0x101e, "    jecxz L101f");
    line(0x101f, "L101f:");
    line(0x101f, "    ret");
    line(0x1020, "L1020:");
    line(0x1020, "    db 0x2e,0xff,0x14,0x8d                  ; call dword ptr cs:[ecx*4 + 0x1040]");
    line(0x1020, "    dd D1040");
    line(0x1028, "    jz short L102a");
    line(0x102a, "L102a:");
    line(0x102a, "    ret");
    const Pieces32 p(a, {0x1000, 0x1010, 0x1020}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    CB_CHECK(p.uses(0x1020).flags);
    CB_CHECK(p.uses(0x1020).gives_flags == (std::set<std::uint64_t>{0x1040}));
    CB_CHECK(p.uses(0x1000).flags);
    CB_CHECK(p.uses(0x1000).gives_flags == (std::set<std::uint64_t>{0x1020}));
    CB_CHECK(!p.uses(0x1010).flags);
});

CB_TEST("build.module_asm32.who_reads_what_a_function_leaves_in_eax_is_seen", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    call L1020");
    line(0x1005, "    add esp, 0x4");
    line(0x1008, "    jz short L1010");
    line(0x100a, "    xor_ eax, eax");       // (another value: this way nothing reads it)
    line(0x100c, "    call L1030");
    line(0x100e, "    mov eax, dword [esp + 0x4]");
    line(0x100f, "    ret");
    line(0x1010, "L1010:");
    line(0x1010, "    test eax, eax");
    line(0x1012, "    ret");
    line(0x1020, "L1020:");
    line(0x1020, "    call L1030");
    line(0x1025, "    ret");
    line(0x1030, "L1030:");
    line(0x1030, "    jmp L1040");
    line(0x1040, "L1040:");
    line(0x1040, "    call L1000");
    line(0x1045, "    movzx eax, al");
    line(0x1048, "    ret");
    const Pieces32 p(a, {0x1000, 0x1020, 0x1030, 0x1040}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    CB_CHECK(p.uses(0x1000).reads == (std::set<std::uint64_t>{0x1020}));
    CB_CHECK(p.uses(0x1000).leaves.empty());
    CB_CHECK(p.uses(0x1020).reads.empty());
    CB_CHECK(p.uses(0x1020).leaves == (std::set<std::uint64_t>{0x1030}));
    CB_CHECK(p.uses(0x1030).leaves == (std::set<std::uint64_t>{0x1040}));
    CB_CHECK(p.uses(0x1040).reads == (std::set<std::uint64_t>{0x1000}));
});

// OLEAUT32's seldom used code stands behind its last function, and 240 functions that go there and back were refused for that function's sake.
CB_TEST("build.module_asm32.a_piece_of_a_function_behind_the_last_one_is_not_the_last_ones", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    test eax, eax");
    line(0x1002, "L1002:");
    line(0x1002, "    jz near L1040");
    line(0x1008, "L1008:");
    line(0x1008, "    ret");
    line(0x1010, "L1010:");
    line(0x1010, "    call L1020");
    line(0x1015, "L1015:");
    line(0x1015, "    ret");
    line(0x1020, "L1020:");                  // (the last function, with a piece of its own behind the first one's)
    line(0x1020, "    jz near L1050");
    line(0x1026, "L1026:");
    line(0x1026, "    call dword [eax + 0x4]");
    line(0x1029, "L1029:");
    line(0x1029, "    ret");
    line(0x1040, "L1040:");
    line(0x1040, "    call L1010");
    line(0x1045, "L1045:");
    line(0x1045, "    jmp near L1008");
    line(0x1050, "L1050:");
    line(0x1050, "    mov eax, [fs:0x0]");
    line(0x1056, "L1056:");
    line(0x1056, "    jmp near L1029");
    const Pieces32 p(a, {0x1000, 0x1010, 0x1020}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    CB_CHECK(p.holder(0x1045) == std::optional<std::uint64_t>(0x1040));
    CB_CHECK(p.uses(0x1000).branches == (std::set<std::uint64_t>{0x1010}));   // (what its piece calls, and no more)
    CB_CHECK(!p.uses(0x1000).pointer);
    CB_CHECK(!p.uses(0x1000).frame_chain);
    CB_CHECK(p.uses(0x1020).branches.empty());
    CB_CHECK(p.uses(0x1020).pointer);
    CB_CHECK(p.uses(0x1020).frame_chain);
    const auto none = [](std::uint64_t) { return std::optional<std::string>(); };
    const auto called = [](std::uint64_t at) { return at == 0x1010 ? std::optional<std::string>("_other") : std::nullopt; };
    const Pieces32::Object o = p.write({{0x1000, "_first"}}, {}, called, none);   // (as assembly it takes its piece along, and not the last function)
    CB_CHECK(o.refused.empty());
    CB_CHECK(o.source.find("L1040:") != std::string::npos);
    CB_CHECK(o.source.find("call _other") != std::string::npos);
    CB_CHECK(o.source.find("L1020:") == std::string::npos);
});

// KERNEL32's BFF752F8 gives the number of a drive in EBX, which C cannot: what a function puts something in without keeping what was there.
CB_TEST("build.module_asm32.the_registers_a_function_does_not_give_back_are_seen", [] {
    const auto of = [](std::initializer_list<const char*> body) {
        Assembly32 a;
        std::uint64_t at = 0x1000;
        a.lines.push_back({at, 0, true, "L1000:"});
        for (const char* text : body) a.lines.push_back({at++, 0, false, std::string("    ") + text});
        const Pieces32::Uses uses = Pieces32(a, {0x1000}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); }).uses(0x1000);
        return std::pair(uses.puts, uses.keeps);
    };
    using Bits = std::pair<unsigned, unsigned>;   // (EBX 1, ESI 2, EDI 4)
    CB_CHECK(of({"mov bl, byte [eax]", "ret"}) == Bits(1, 0));
    CB_CHECK(of({"push ebx", "mov_ ebx, eax", "pop ebx", "ret"}) == Bits(1, 1));
    CB_CHECK(of({"push esi", "push edi", "rep movsd", "pop edi", "pop esi", "ret"}) == Bits(6, 6));
    CB_CHECK(of({"mov dword [esp + 0x4], esi", "sub_ esi, esi", "ret"}) == Bits(2, 2));
    CB_CHECK(of({"db 0x64,0x8b,0x1d,0,0,0,0          ; mov ebx, dword ptr fs:[0]", "ret"}) == Bits(1, 0));
    CB_CHECK(of({"mov edi, edi", "lea esi, [esi]", "cmp ebx, 1", "push dword [ebx]", "mov dword [esi], edi", "ret"}) == Bits(0, 0));
});

// KERNEL32's row of returns behind its handler of a fault: only the first was kept, and RealAudio Player crashed.
CB_TEST("build.module_asm32.a_function_entered_at_a_distance_is_seen_and_kept_whole", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    db 0x8d,0x89                            ; lea ecx, [ecx + 0x1020]");
    line(0x1000, "    dd L1020");
    line(0x1006, "L1006:");
    line(0x1006, "    jmp ecx");
    line(0x1020, "L1020:");
    line(0x1020, "    ret");
    line(0x1021, "            db   0C2h, 004h, 000h");
    line(0x1030, "L1030:");
    line(0x1030, "    lea ecx, [ecx + D2000]");
    line(0x1036, "L1036:");
    line(0x1036, "    lea eax, [eax*4 + L1020]");
    line(0x103d, "L103d:");
    line(0x103d, "    ret");
    const Pieces32 p(a, {0x1000, 0x1020, 0x1030}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    CB_CHECK(p.uses(0x1000).entered == (std::set<std::uint64_t>{0x1020}));
    CB_CHECK(p.uses(0x1030).entered.empty());
    const auto made = p.write({{0x1000, "_handler"}, {0x1020, "_returns"}}, {}, kFunction, kData);
    CB_CHECK(has(made.source, "0C2h, 004h, 000h"));
});

// COMCTL32's toolbar: `and eax, [edi*4 + table - 409h*4]` names the middle of another function. Taken as that function's, buttons were missing and greyed.
CB_TEST("build.module_asm32.a_table_read_by_a_number_that_begins_high_is_counted_from_the_data", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    db 0x23,0x04,0xbd                       ; and eax, dword ptr [edi*4 + 0x1013]");
    line(0x1000, "    dd L1010+3");
    line(0x1007, "L1007:");
    line(0x1007, "    mov eax, dword [ecx*4 + L1010]");
    line(0x100e, "L100e:");
    line(0x100e, "    ret");
    line(0x1010, "L1010:");
    line(0x1010, "    mov eax, 0x12345678");
    line(0x1015, "L1015:");
    line(0x1015, "    ret");
    const Pieces32 p(a, {0x1000, 0x1010}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    CB_CHECK(p.within_instruction(0x1013));
    CB_CHECK(!p.within_instruction(0x1010));
    CB_CHECK(!p.within_instruction(0x1015));
    const auto made = p.write({{0x1000, "_first"}}, {}, kFunction, kData, std::nullopt,
                              [](std::uint64_t at, bool) { return std::optional<std::string>(std::format("_table-0x{:x}", 0x2000 - at)); });
    CB_CHECK(made.refused.empty());
    CB_CHECK(has(made.source, "dd (_table-0xff0)+3"));
    CB_CHECK(has(made.source, "[ecx*4 + (_table-0xff0)]"));
});

// However far the data is, no table begins inside an instruction or behind one that goes on: OPENGL32's sizes by GL_VERTEX_ARRAY (8074h), SHELL32's menu
// texts from 3730h. Behind a `ret` one may (a table of the code itself), and that is asked for as near only.
CB_TEST("build.module_asm32.a_table_counted_from_far_in_front_of_the_data_is_told_from_one_in_the_code", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    mov eax, dword [eax*4 + L1025+1]");
    line(0x1007, "L1007:");
    line(0x1007, "    lea ebp, [edi*8 + L1025]");
    line(0x100e, "L100e:");
    line(0x100e, "    mov ecx, dword [ecx*4 + L1020]");
    line(0x1015, "L1015:");
    line(0x1015, "    lea esi, [edx + L1025+3]");
    line(0x101b, "L101b:");
    line(0x101b, "    ret");
    line(0x1020, "L1020:");
    line(0x1020, "    mov eax, 0x12345678");
    line(0x1025, "L1025:");
    line(0x1025, "    mov edx, 0x12345678");
    line(0x102a, "L102a:");
    line(0x102a, "    ret");
    const Pieces32 p(a, {0x1000, 0x1020}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    const auto made = p.write({{0x1000, "_first"}}, {}, kFunction, kData, std::nullopt, [](std::uint64_t at, bool inside) {
        return inside ? std::optional<std::string>(std::format("_table-0x{:x}", 0x8000 - at)) : std::nullopt;
    });
    CB_CHECK(made.refused.empty());
    CB_CHECK(has(made.source, "[eax*4 + (_table-0x6fdb)+1]"));
    CB_CHECK(has(made.source, "[edi*8 + (_table-0x6fdb)]"));
    CB_CHECK(has(made.source, "[ecx*4 + _other@4]"));   // (where a function begins a table may, for all that is known)
    CB_CHECK(has(made.source, "[edx + (_table-0x6fdb)+3]"));
    // A table of the code itself whose numbers begin at 1: the place an element before it is inside an instruction, and stays where it is.
    line(0x102b, "D102b:");
    line(0x102b, "    db 0xcc,0xcc");
    line(0x102d, "D102d:");
    line(0x102d, "    db 0x01,0xfe,0x00,0x00,0x04,0xfc,0x00,0x00");
    const Pieces32 with_table(a, {0x1000, 0x1020}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    const auto kept = with_table.write({{0x1000, "_first"}}, {}, kFunction, kData, std::nullopt, [](std::uint64_t at, bool inside) {
        return inside ? std::optional<std::string>(std::format("_table-0x{:x}", 0x8000 - at)) : std::nullopt;
    });
    CB_CHECK(kept.refused.empty());
    CB_CHECK(has(kept.source, "[eax*4 + L1025+1]"));
    CB_CHECK(has(kept.source, "[edi*8 + L1025]"));
});

// The end of a table between two functions is written as the next function's place, which is somewhere else in what is built (MSJAVA's classes)
CB_TEST("build.module_asm32.a_table_that_ends_where_code_begins_ends_there_wherever_that_code_is", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "D1000:");
    line(0x1000, "    dd 1");
    line(0x1010, "D1010:");
    line(0x1010, "    dd 2");
    line(0x1020, "L1020:");
    line(0x1020, "    ret");
    line(0x1030, "L1030:");
    line(0x1030, "    mov edx, D1000");
    line(0x1035, "    cmp edx, L1020");
    line(0x103b, "    cmp esi, L1020+4");
    line(0x1041, "    cmp edi, L1030");
    line(0x1047, "    ret");
    line(0x1050, "L1050:");
    line(0x1050, "    cmp edx, L1020");
    line(0x1056, "    ret");
    const Pieces32 p(a, {0x1020, 0x1030, 0x1050}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    const auto uses = p.uses(0x1030);
    CB_CHECK(uses.ends == (std::map<std::uint64_t, std::uint64_t>{{0x1020, 0x1000}}));
    CB_CHECK(uses.past == (std::set<std::uint64_t>{0x1020, 0x1024}));
    CB_CHECK(uses.data == (std::set<std::uint64_t>{0x1000}));
    CB_CHECK(p.uses(0x1050).ends.empty());   // (a function compared with, no table named)
    const auto made = p.write({{0x1030, "_walk"}}, {}, [](std::uint64_t) { return std::optional<std::string>("_next"); }, [](std::uint64_t at) { return std::optional<std::string>(std::format("_data+0x{:x}", at - 0x1000)); });
    CB_CHECK((made.source.find("cmp edx, (_data+0x0+0x20)") != std::string::npos));
    CB_CHECK((made.source.find("cmp esi, (_data+0x0+0x20)+4") != std::string::npos));
    CB_CHECK(!(made.source.find("_next") != std::string::npos));
});

CB_TEST("build.module_asm32.a_function_that_takes_its_numbers_on_the_floating_point_stack_is_told", [] {
    const auto takes = [](const std::vector<std::string>& lines) {
        Assembly32 a;
        a.lines.push_back({0x1000, 0, true, "L1000:"});
        std::uint64_t at = 0x1000;
        for (const std::string& l : lines) {
            if (l.ends_with(':')) a.lines.push_back({at = 0x2000, 0, true, l});
            else a.lines.push_back({at++, 0, false, "    " + l});
        }
        return Pieces32(a, {0x1000, 0x2000}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); }).takes_floats(0x1000);
    };
    CB_CHECK(takes({"jmp near L2000", "L2000:", "fstp st0", "fstp st0", "fld1", "ret"}));   // (CRTDLL's pow)
    CB_CHECK(takes({"push ebp", "sub esp, 8", "fistp qword [ebp - 8]", "ret"}));             // (_ftol)
    CB_CHECK(takes({"fld qword [esp + 4]", "faddp st1", "ret"}));
    CB_CHECK(!takes({"fld qword [esp + 4]", "fmul qword [esp + 12]", "fstp qword [eax]", "ret"}));
    CB_CHECK(!takes({"fld1", "fld st0", "fxch st1", "faddp st1", "ret"}));
    CB_CHECK(!takes({"fnstcw word [esp]", "fldcw word [esp]", "ret"}));
    CB_CHECK(!takes({"call L2000", "fstp qword [esp]", "ret"}));   // (what the call gave)
});

CB_TEST("build.module_asm32.a_virtual_method_called_with_its_object_in_ecx_is_told_from_a_plain_pointer", [] {
    const auto object = [](std::vector<std::string> lines) {
        Assembly32 a;
        a.lines.push_back({0x1000, 0, true, "L1000:"});
        for (const std::string& l : lines) a.lines.push_back({0x1000, 0, false, "    " + l});
        return Pieces32(a, {0x1000}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); }).uses(0x1000).object;
    };
    CB_CHECK(object({"mov ecx, dword [esi + 4]", "test ecx, ecx", "push 1", "mov eax, dword [ecx]", "call dword [eax]"}));   // (MSVCRT40's ios)
    CB_CHECK(object({"mov_ ecx, esi", "call edi"}));
    CB_CHECK(object({"mov eax, dword [ecx]", "jmp dword [eax + 8]"}));   // (what it was called with)
    CB_CHECK(!object({"mov ecx, dword [eax]", "push eax", "call dword [ecx + 8]"}));   // (COM: the table)
    CB_CHECK(!object({"mov ecx, dword [ebp + 8]", "push ecx", "call dword [D2000]"}));
    CB_CHECK(!object({"push ebp", "mov_ ebp, esp", "mov ecx, dword [ebp + 8]", "add ecx, 24", "mov edx, 1", "push 1", "call dword [ebp + 28]"}));   // (a function it is given: IMAGEHLP's readers)
    CB_CHECK(object({"mov ebp, dword [esi]", "mov_ ecx, esi", "call dword [ebp + 28]"}));   // (EBP is no frame: the table)
    CB_CHECK(!object({"mov ecx, dword [ebp + 8]", "call dword [__imp_Beep]", "call esi"}));
    CB_CHECK(!object({"mov ecx, 5", "rep movsd", "call esi"}));
    CB_CHECK(!object({"call dword [D2000]"}));
    CB_CHECK(object({"push dword [edx + 0x50]", "mov edx, dword [edx + 0x18]", "call dword [ecx + 0xe90]"}));   // (OPENGL32: ECX, EDX and one on the stack)
    CB_CHECK(!object({"mov edx, dword [eax]", "push eax", "call dword [edx + 8]"}));   // (COM: the table)
    CB_CHECK(!object({"mov edx, 7", "push edx", "call esi"}));
    CB_CHECK(!object({"xor edx, edx", "div ecx", "push eax", "call esi"}));
});

// A place that is no function of the list belongs to the function around it: written by itself as well, its labels stood there twice and the module's
// assembly was refused as a whole (FM20, a function behind another one's table)
CB_TEST("build.module_asm32.a_place_inside_a_function_is_written_with_it_and_once", [] {
    Assembly32 a;
    const auto line = [&](std::uint64_t at, const char* text) { a.lines.push_back({at, 0, std::string_view(text).ends_with(":"), text}); };
    line(0x1000, "L1000:");
    line(0x1000, "    ret");
    line(0x1010, "L1010:");
    line(0x1010, "    dec esi");
    line(0x1011, "    jne short L1010");
    line(0x1013, "    ret");
    line(0x1020, "L1020:");
    line(0x1020, "    ret");
    const Pieces32 p(a, {0x1000, 0x1020}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); });
    const auto name = [](std::uint64_t at) { return at == 0x1000 ? std::optional<std::string>("_first") : std::nullopt; };
    const auto none = [](std::uint64_t) { return std::optional<std::string>(); };
    for (const bool both : {false, true}) {
        std::map<std::uint64_t, std::string> wanted{{0x1010, ""}};
        if (both) wanted[0x1000] = "_first";
        const auto made = p.write(wanted, {}, name, none);
        CB_CHECK(made.refused.empty());
        CB_CHECK(made.symbols.contains(0x1000));
        const std::size_t at = made.source.find("L1010:");
        CB_CHECK(at != std::string::npos && made.source.find("L1010:", at + 1) == std::string::npos);
        CB_CHECK(made.source.find("L1020:") == std::string::npos);
    }
});

// MSPAINT's 4277A9, which its function calls to destroy a list: the object is in the function's frame.
CB_TEST("build.module_asm32.a_function_that_runs_on_into_the_next_is_seen", [] {
    const auto of = [](const char* last) {
        Assembly32 a;
        a.lines.push_back({0x1000, 0, true, "L1000:"});
        a.lines.push_back({0x1000, 0, false, "    cmp dword [L5000], 0x0"});
        a.lines.push_back({0x1007, 0, false, std::string("    ") + last});
        a.lines.push_back({0x1008, 0, true, "L1008:"});
        a.lines.push_back({0x1008, 0, false, "    ret"});
        return Pieces32(a, {0x1000, 0x1008}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); }).uses(0x1000).runs_on;
    };
    CB_CHECK(of("push ebp") == std::optional<std::uint64_t>(0x1008));
    CB_CHECK(of("db 0x8b, 0xec   ; mov ebp, esp") == std::optional<std::uint64_t>(0x1008));
    for (const char* last : {"ret", "ret 0x4", "jmp near L2000", "call L2000", "int3", "db 0x0"}) CB_CHECK(!of(last));
});

// MSHTML's sub_0302C0 takes its object in ECX and ends in a jump through a table: no declaration says so, and C that called it gave it none.
CB_TEST("build.module_asm32.the_registers_a_function_takes_are_seen", [] {
    const auto of = [](std::initializer_list<const char*> body) {
        Assembly32 a;
        std::uint64_t at = 0x1000;
        a.lines.push_back({at, 0, true, "L1000:"});
        for (const char* text : body) {
            const bool label = std::string_view(text).ends_with(":");
            if (label) at = 0x1000 + (text[3] - '0') * 0x10;   // (L1010: and so on)
            a.lines.push_back({label ? at : at++, 0, label, label ? std::string(text) : std::string("    ") + text});
        }
        a.lines.push_back({0x2000, 0, true, "L2000:"});
        a.lines.push_back({0x2000, 0, false, "    ret"});
        return Pieces32(a, {0x1000, 0x2000}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); }).uses(0x1000);
    };
    CB_CHECK_EQ(of({"mov ecx, dword [ecx + 0x30]", "mov eax, strict dword 0", "test ecx, ecx", "add ecx, 0x34", "mov eax, dword [ecx]", "jmp dword [eax + 0x10]"}).takes, 1U);
    CB_CHECK_EQ(of({"mov eax, dword [edx]", "ret"}).takes, 2U);
    CB_CHECK_EQ(of({"push ecx", "xor ecx, ecx", "mov eax, ecx", "cdq", "idiv ecx", "ret"}).takes, 0U);
    CB_CHECK_EQ(of({"push ecx", "call L2000", "mov eax, ecx", "ret"}).takes, 0U);   // (what the call left)
    CB_CHECK_EQ(of({"mov edx, edx", "or ecx, 0xffffffff", "repne scasb", "ret"}).takes, 0U);
    CB_CHECK_EQ(of({"rep movsd", "ret"}).takes, 1U);
    // (on one of two ways only)
    CB_CHECK_EQ(of({"test eax, eax", "je near L1010", "mov ecx, 5", "ret", "L1010:", "mov eax, dword [ecx]", "ret"}).takes, 1U);
    // what it leaves to a function it calls, or goes on into, as it was given
    CB_CHECK(of({"mov edx, 5", "jmp near L2000"}).leaves_to == (std::map<std::uint64_t, unsigned>{{0x2000, 1U}}));
    CB_CHECK(of({"mov ecx, dword [eax + 0x14]", "call L2000", "ret"}).leaves_to == (std::map<std::uint64_t, unsigned>{{0x2000, 2U}}));
});

CB_TEST("build.module_asm32.a_piece_that_uses_its_caller_s_frame_is_seen", [] {
    const auto of = [](std::initializer_list<const char*> body) {
        Assembly32 a;
        std::uint64_t at = 0x1000;
        a.lines.push_back({at, 0, true, "L1000:"});
        for (const char* text : body) a.lines.push_back({at++, 0, false, std::string("    ") + text});
        return Pieces32(a, {0x1000}, [](std::uint64_t, std::uint64_t) { return std::optional<cb::ByteView>(); }).uses(0x1000).callers_frame;
    };
    CB_CHECK(of({"mov ecx, [ebp - 0x10]", "jmp near L16137"}));
    CB_CHECK(of({"lea ecx, [ebp - 0x18]", "jmp near L16137"}));
    CB_CHECK(of({"push ebp", "mov eax, [ebp - 0x10]", "mov ebp, esp", "ret"}));
    CB_CHECK(!of({"push ebp", "mov ebp, esp", "mov ecx, [ebp + 0x8]", "pop ebp", "ret"}));
    CB_CHECK(!of({"push ebp", "db 0x8b, 0xec   ; mov ebp, esp", "mov ecx, [ebp + 0x8]", "pop ebp", "ret"}));
    CB_CHECK(!of({"push ebp", "xor ebp, ebp", "mov eax, [ebp + 0x401000]", "pop ebp", "ret"}));
    CB_CHECK(!of({"mov eax, L2000", "call L3000", "mov ecx, [ebp - 0x10]", "ret"}));   // (__EH_prolog makes the frame)
    CB_CHECK(!of({"mov ecx, [esp + 0x4]", "jmp near L16137"}));
});

// C that calls a place by its address is linked to an empty stand-in unless a function is there (MSHTML's 63595914): its instructions are kept instead.
CB_TEST("build.module_asm32.a_call_of_a_place_without_a_function_is_told", [] {
    using cb::build::module::internal::calls_an_unknown_place;
    const auto known = [](std::uint64_t a) { return a == 0x63598144; };
    CB_CHECK(!calls_an_unknown_place("void f(void)\n{\n  func_0x63598144();\n  sub_016880();\n}", known));
    CB_CHECK_EQ(calls_an_unknown_place("void f(void)\n{\n  func_0x63598144();\n  func_0x63595914();\n}", known).value_or(0), std::uint64_t{0x63595914});
    using cb::build::module::internal::calls_an_import_slot;
    const auto slot = [](std::uint64_t a) { return a == 0x401000; };
    CB_CHECK(!calls_an_import_slot("void f(void)\n{\n  sub_001004();\n}", 0x400000, slot));
    CB_CHECK_EQ(calls_an_import_slot("void f(void)\n{\n  sub_001004();\n  sub_001000();\n}", 0x400000, slot).value_or(0), std::uint64_t{0x401000});
});

// An object that needs a name only an empty stand-in has is told by it (OLE2DISP's VarDateFromI2 and SUB82).
CB_TEST("build.module.what_has_no_body_is_told", [] {
    using cb::build::module::internal::missing_of;
    CB_CHECK_EQ(missing_of({"_CONCAT26", "__aullshr", "_SUB82", "_CONCAT26"}, {"_SUB82", "_CONCAT26", "_ROUND"}), std::string("_CONCAT26, _SUB82"));
    CB_CHECK_EQ(missing_of({"__aullshr"}, {"_SUB82"}), std::string());
});
