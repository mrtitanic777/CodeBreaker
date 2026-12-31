// Tests of the comparison with Microsoft C 8, and the comparison itself on the functions of tests/testdata/compiler16.
#include "build/compare/compiler_compare.hpp"

#include <iostream>
#include <set>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace compare = cb::build::compare;

CB_TEST("compiler_compare.a_record_is_read_as_it_was_written", [] {
    const std::string text = "# /AM /Ox\nadd 55 8b .. .. cb\nnone cb\n# /AM /Os\n! f.c(3) : error C2059: syntax error\n";
    const std::vector<compare::Compiled> read = compare::parse_expected(text);
    CB_CHECK_EQ(read.size(), std::size_t{2});
    CB_CHECK_EQ(read[0].functions.size(), std::size_t{2});
    CB_CHECK_EQ(read[1].refused, std::string("f.c(3) : error C2059: syntax error"));
    CB_CHECK_EQ(compare::expected_text(read), text);
    CB_CHECK_THROWS_AS(cb::FormatError, compare::parse_expected("add 55\n"));          // (no switches before it)
    CB_CHECK_THROWS_AS(cb::FormatError, compare::parse_expected("# /Ox\nadd 5g\n"));   // (not a number)
});

CB_TEST("compiler_compare.the_linkers_bytes_are_not_compared_but_their_places_are", [] {
    const auto code = [](const char* text) { return compare::code_from_text(text); };
    CB_CHECK(compare::same_code(code("9a .. .. .. .. cb"), code("9a .. .. .. .. cb")));
    CB_CHECK(!compare::same_code(code("a1 .. .. cb"), code("a1 00 00 cb")));
    CB_CHECK(!compare::same_code(code("55 cb"), code("55 cb 90")));
    CB_CHECK(!compare::same_code(code("55 cb"), code("56 cb")));
});

CB_TEST("compiler_compare.the_first_line_names_the_switches", [] {
    using V = std::vector<std::string>;
    CB_CHECK((compare::switches_of("/* switches: /AM /Ox; /AM /G3s /Oxs */\nint a;\n", "/Od") == V{"/AM /Ox", "/AM /G3s /Oxs"}));
    CB_CHECK((compare::switches_of("int a;\n", "/Od") == V{"/Od"}));
});

// (Open Watcom's generator, which takes what ours does not, passes _fastcall's arguments in other registers) It goes with OpenWatcom's compilers.
CB_TEST("compiler_compare.fastcall_is_refused_where_our_generator_does_not_take_the_function", [] {
    const cb::fs::ScopedTempDir folder("cbfast");
    cb::fs::write_text(folder.path() / "own.c", "extern float x; int _near _fastcall f(int a) { x = x * 2; return a; }\n");
    cb::fs::write_text(folder.path() / "calls.c", "extern float x; extern int _near _fastcall f(int a); int g(int a) { x = x * 2; return f(a) + 1; }\n");
    cb::fs::write_text(folder.path() / "other.c", "extern float x; extern int f(int a); int g(int a) { x = x * 2; return f(a) + 1; }\n");
    for (const char* file : {"own.c", "calls.c", "other.c"}) CB_CHECK_EQ(compare::compile_ours(folder.path(), file, "/AM /G2s /Oxs").refused, "");
    // (numbers of 8 bytes, which Microsoft C 8 does not have, are what ours leaves to Open Watcom's)
    for (const char* file : {"own.c", "calls.c", "other.c"}) cb::fs::write_text(folder.path() / file, cb::text::replace_all(cb::fs::read_text(folder.path() / file), "float", "long long"));
    for (const char* file : {"own.c", "calls.c"}) CB_CHECK(compare::compile_ours(folder.path(), file, "/AM /G2s /Oxs").refused.find("_fastcall") != std::string::npos);
    CB_CHECK_EQ(compare::compile_ours(folder.path(), "other.c", "/AM /G2s /Oxs").refused, "");
});

namespace {

std::string our_code(const char* source, std::string_view switches) {
    const cb::fs::ScopedTempDir folder("cbcode");
    cb::fs::write_text(folder.path() / "a.c", source);
    const compare::Compiled made = compare::compile_ours(folder.path(), "a.c", switches, {.own_front = true});
    CB_CHECK_EQ(made.refused, std::string());
    CB_CHECK_EQ(made.functions.size(), std::size_t{1});
    return made.functions.empty() ? std::string() : compare::code_text(made.functions.begin()->second);
}

}  // namespace

// A far pointer whose offset is in a register while its segment is in the frame: the call reads both from the frame, through SS (LZEXPAND's 11:095E called
// through DS, and the offset in the frame was an old one).
CB_TEST("compiler_compare.a_call_through_a_far_pointer_half_in_a_register_reads_the_frame", [] {
    const std::string code = our_code("typedef int __cdecl code(); extern unsigned go, gs; extern int g; extern int _far f(int);\n"
                                      "int _far _loadds a(code _far *p, int n) {\n"
                                      "  if ((((unsigned *)&p)[1] == 0 && (unsigned)p == 0) || n < 0) n = 0;\n"
                                      "  if (n == 0) p = (code _far *)0;\n"
                                      "  if (f(n)) { if (((unsigned *)&p)[1] != 0 || (unsigned)p != 0) (*p)(n); return 0; }\n"
                                      "  go = (unsigned)p; gs = ((unsigned *)&p)[1]; if (((unsigned *)&p)[1] != 0 || (unsigned)p != 0) g = n;\n"
                                      "  return 1; }\n", "/AM /G3s /Oxs");
    CB_CHECK(code.find("89 76 06 ff 5e 06") != std::string::npos);   // mov [bp+6], si / call far [bp+6]
    CB_CHECK(code.find("ff 1f") == std::string::npos);               // call far [bx]
});

// The C of a module may be a library's, whose stack is not in DS, in the functions that do not load DS too.
CB_TEST("compiler_compare.a_record_in_the_frame_is_copied_from_ss_in_a_modules_c", [] {
    const char* const source = "struct r { int a[9]; }; extern struct r gr; void a(int i) { struct r x; x.a[i] = i; gr = x; }\n";
    CB_CHECK(our_code(source, "/AMw /G3s /Oxsh").find("16 1f") != std::string::npos);   // push ss / pop ds
    CB_CHECK(our_code(source, "/AM /G3s /Oxs").find("16 1f") == std::string::npos);    // (as Microsoft C 8 has it, its SS being DS)
});

namespace {

// Every function the lane's list of agreements names (file, switches, function: tabs between) is still Microsoft's, byte for byte. A change that makes
// more of them so adds them there (cb_compiler_compare <folder> --agree --front). With Open Watcom's reader in front, those of agreed.own_front.txt (agreed.vc20.own_front.txt ...) are not asked.
void agreements_hold(const std::filesystem::path& folder, const compare::Lane& lane) {
    const std::string only_ours = lane.own_front ? std::string() : cb::fs::read_text(folder / cb::text::replace_all(lane.agreed_file(), ".txt", ".own_front.txt"));
    std::set<std::string_view> not_asked;
    for (const std::string_view line : cb::text::lines(only_ours)) not_asked.insert(line);
    std::set<std::string> same;
    for (const compare::Row& r : compare::compare_folder(folder, 4, lane))
        if (r.same) same.insert(compare::agreement_line(r));
    std::size_t agreed = 0;
    const std::string list = cb::fs::read_text(folder / lane.agreed_file());
    for (const std::string_view line : cb::text::lines(list)) {
        if (line.empty() || not_asked.contains(line)) continue;
        ++agreed;
        if (!same.contains(std::string(line))) std::cout << "  no longer Microsoft's: " << line << "\n";
        CB_CHECK(same.contains(std::string(line)));
    }
    CB_CHECK(agreed > 0);
}

}  // namespace

CB_TEST("compiler_compare.what_agreed_with_microsoft_c_8_still_does", [] {
    agreements_hold(cb::testing::data_path("build/testdata/compiler16"), {.own_front = true});
});

CB_TEST("compiler_compare.what_agreed_with_the_32_bit_compilers_still_does", [] {
    for (const char* record : {"vc20", "vc40"}) agreements_hold(cb::testing::data_path("build/testdata/compiler32"), {compare::Lane::Bits::ThirtyTwo, record, true});
});

// (as long as the module builds can use it: CB_OWN_FRONT=0 with CB_WINCOMPILER=1)
CB_TEST("compiler_compare.what_agreed_behind_open_watcoms_reader_still_does", [] {
    (void)cb::testing::opt_in("CB_TEST_OLD_READER", "1, for our generators behind Open Watcom's reader of C");
    agreements_hold(cb::testing::data_path("build/testdata/compiler16"), {});
    for (const char* record : {"vc20", "vc40"}) agreements_hold(cb::testing::data_path("build/testdata/compiler32"), {compare::Lane::Bits::ThirtyTwo, record});
});

CB_TEST("compiler_compare.each_lane_has_its_own_records", [] {
    const compare::Lane c8, vc20{compare::Lane::Bits::ThirtyTwo, "vc20"};
    CB_CHECK_EQ(c8.record_of("a/loops.c").generic_string(), std::string("a/loops.expected"));
    CB_CHECK_EQ(vc20.record_of("a/loops.c").generic_string(), std::string("a/loops.vc20.expected"));
    CB_CHECK_EQ(vc20.agreed_file(), std::string("agreed.vc20.txt"));
});
