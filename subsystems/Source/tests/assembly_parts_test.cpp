// Tests of a program's assembly files, cut out of its listing (source/assembly_parts.hpp).
#include "source/assembly_parts.hpp"

#include <vector>

#include "core/testing.hpp"

namespace cb::source::assembly_parts {
namespace {

constexpr std::string_view kListing =
    "; T.DLL -- assembled with NASM: nasm -f bin -o T.DLL this file\n"
    "bits 32\n"
    "IMAGE equ 0x400000\n"
    "section .text progbits start=0x200 vstart=0x401000 align=1\n"
    "L401000:\n"
    "    ret\n"
    "    nop\n"
    "L401002:\n"
    "    mov eax, [D402000]\n"
    "    call L401000\n"
    "L40100c:\n"
    "    dec eax\n"
    "    jnz short L40100c\n"
    "    call [__imp_Beep]\n"
    "    cmp dword [D402008], 5\n"
    "    lss sp, [D402000]\n"
    "    mov [bp+6], ax\n"
    "    inc dword [0xffdff2e0]\n"
    "    lidt [edx+0xfe]\n"
    "    str ecx\n"
    "    int3\n"
    "    ret\n"
    "L40103b:\n"
    "    ret\n"
    "section .data progbits start=0x400 vstart=0x402000 align=1\n"
    "D402000:\n"
    "    dd IMAGE+0x1000\n"
    "D402004:\n";

Names names_of_it() {
    Names n;
    n.program = "t.dll";
    n.linker = {{0x401000, "_Before@0"}, {0x401002, "_Count@4"}, {0x40100C, "again"}, {0x402000, "_Total"}};
    n.shared = {0x401000, 0x401002, 0x402000};
    n.functions = {{0x401000, "Before"}, {0x401002, "CountDown"}};
    n.variables = {{0x402000, 4, "Total"}, {0x402004, 8, "Pair"}};
    n.imports = {{"__imp_Beep", 0x403000}};
    return n;
}

bool has(std::string_view text, std::string_view what) { return text.find(what) != std::string_view::npos; }

CB_TEST("source.assembly_parts.a_file_of_a_program_is_cut_out_with_its_names", [] {
    const Listing listing(kListing);
    Names names = names_of_it();
    names.linker[0x403000] = "__imp__Beep@8";
    const Cut made = cut(listing, {"count.asm", {{0x401002, 0x39}, {0x40100C, 4}}}, names);   // (a span within another is the same code)
    CB_CHECK_EQ(made.why, "");
    for (const char* line : {"\n_Count@4:\n", "\n_CountDown:\n", "public _Count@4\n", "public _CountDown\n", "\nagain:\n", "jnz short again", "call _Before@0", "call dword ptr [__imp__Beep@8]",
                             "extrn _Before@0:near\n", "extrn _Total:byte\n", "extrn __imp__Beep@8:byte\n", "_Pair+4", "lss sp, dword ptr [_Total]", "67h", "inc dword ptr ds:[0ffdff2e0h]", "lidt fword ptr [edx+0feh]", "db 00Fh, 000h, 0C9h", "\n        int 3\n", "\n        end\n"})
        CB_CHECK_EQ(has(made.text, line) ? std::string(line) : made.text, line);   // (the whole text, when a line of it is missing)
    CB_CHECK(!has(made.text, "; jmp") && !has(made.text, "; call"));   // (bytes would reach their place only from where they were)
    CB_CHECK(!has(made.text, "public again"));   // (a label of its own: no other file sees it)
    CB_CHECK(!has(made.text, "401000") && !has(made.text, "401002"));
});

CB_TEST("source.assembly_parts.a_label_without_an_underscore_has_the_name_the_c_calls_it_by", [] {
    const Listing listing(kListing);
    Names names = names_of_it();
    names.linker[0x402000] = "Total", names.linker[0x40100C] = "again", names.linker[0x403000] = "__imp__Beep@8";
    names.variables.insert(names.variables.begin(), {0x40100C, 1, "again"});
    const std::string with_c = cut(listing, {"count.asm", {{0x401002, 0x39}}}, names).text;
    CB_CHECK(has(with_c, "extrn _Total:byte\n") && !has(with_c, "extrn Total"));   // (a variable of the C's)
    CB_CHECK(has(with_c, "\nagain:\n_again:\n") && has(with_c, "public _again\n"));
    names.assembly = {{0x401002, 0x40103B}, {0x402000, 0x402004}};
    CB_CHECK(has(cut(listing, {"count.asm", {{0x401002, 0x39}}}, names).text, "extrn Total:byte\n"));   // (one of another file of assembly)
});

CB_TEST("source.assembly_parts.a_label_named_like_a_register_has_another_name", [] {
    const Listing listing(kListing);
    Names names = names_of_it();
    names.linker[0x402000] = "dr4", names.linker[0x40100C] = "CX", names.linker[0x403000] = "__imp__Beep@8";
    names.variables.clear();
    names.shared.erase(0x402000);
    const std::string text = cut(listing, {"cpu.asm", {{0x401002, 0x39}}}, names).text;
    for (const char* line : {"extrn dr4_:byte\n", "[dr4_]", "\nCX_:\n", "jnz short CX_\n"}) CB_CHECK_EQ(has(text, line) ? std::string(line) : text, line);
});

CB_TEST("source.assembly_parts.what_cannot_be_cut_says_why", [] {
    const Listing listing(kListing);
    const Names names = names_of_it();
    CB_CHECK_EQ(cut(listing, {"a.asm", {{0x401003, 4}}}, names).text, "");        // nothing begins there
    CB_CHECK(has(cut(listing, {"a.asm", {{0x402000, 4}}}, names).why, "loaded"));  // it counts from the image's start
    CB_CHECK(has(cut(listing, {"a.asm", {{0x401002, 0x1002}}}, names).why, "two sections"));
    const Names none{"t.dll", {}, {}, {}, {}, {}, {}};
    const Cut unnamed = cut(listing, {"a.asm", {{0x401002, 0x39}}}, none);
    CB_CHECK(unnamed.text.empty() && !unnamed.why.empty());
});

CB_TEST("source.assembly_parts.a_listing_needs_a_label_where_each_span_begins_and_ends", [] {
    const std::vector<File> files{{"a.asm", {{0x10, 6}, {0x20, 2}}}, {"b.asm", {{0x16, 4}}}};
    CB_CHECK(marks(files, {{0x13, "_In"}, {0x1C, "_Out"}}) == (std::set<Va>{0x10, 0x13, 0x16, 0x1A, 0x20, 0x22}));
});

}  // namespace
}  // namespace cb::source::assembly_parts
