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

// (Open Watcom's generator, which takes what ours does not, passes _fastcall's arguments in other registers)
CB_TEST("compiler_compare.fastcall_is_refused_where_our_generator_does_not_take_the_function", [] {
    const cb::fs::ScopedTempDir folder("cbfast");
    cb::fs::write_text(folder.path() / "own.c", "extern float x; int _near _fastcall f(int a) { x = x * 2; return a; }\n");
    cb::fs::write_text(folder.path() / "calls.c", "extern float x; extern int _near _fastcall f(int a); int g(int a) { x = x * 2; return f(a) + 1; }\n");
    cb::fs::write_text(folder.path() / "other.c", "extern float x; extern int f(int a); int g(int a) { x = x * 2; return f(a) + 1; }\n");
    for (const char* file : {"own.c", "calls.c"}) CB_CHECK(compare::compile_ours(folder.path(), file, "/AM /G2s /Oxs").refused.find("_fastcall") != std::string::npos);
    CB_CHECK(compare::compile_ours(folder.path(), "other.c", "/AM /G2s /Oxs").refused.empty());
});

namespace {

// Every function the lane's list of agreements names (file, switches, function: tabs between) is still Microsoft's, byte for byte. A change that makes
// more of them so adds them there (cb_compiler_compare <folder> --agree).
void agreements_hold(const std::filesystem::path& folder, const compare::Lane& lane) {
    std::set<std::string> same;
    for (const compare::Row& r : compare::compare_folder(folder, 4, lane))
        if (r.same) same.insert(compare::agreement_line(r));
    std::size_t agreed = 0;
    const std::string list = cb::fs::read_text(folder / lane.agreed_file());
    for (const std::string_view line : cb::text::lines(list)) {
        if (line.empty()) continue;
        ++agreed;
        if (!same.contains(std::string(line))) std::cout << "  no longer Microsoft's: " << line << "\n";
        CB_CHECK(same.contains(std::string(line)));
    }
    CB_CHECK(agreed > 0);
}

}  // namespace

CB_TEST("compiler_compare.what_agreed_with_microsoft_c_8_still_does", [] {
    agreements_hold(cb::testing::data_path("build/testdata/compiler16"), {});
});

CB_TEST("compiler_compare.what_agreed_with_the_32_bit_compilers_still_does", [] {
    for (const char* record : {"vc20", "vc40"}) agreements_hold(cb::testing::data_path("build/testdata/compiler32"), {compare::Lane::Bits::ThirtyTwo, record});
});

CB_TEST("compiler_compare.each_lane_has_its_own_records", [] {
    const compare::Lane c8, vc20{compare::Lane::Bits::ThirtyTwo, "vc20"};
    CB_CHECK_EQ(c8.record_of("a/loops.c").generic_string(), std::string("a/loops.expected"));
    CB_CHECK_EQ(vc20.record_of("a/loops.c").generic_string(), std::string("a/loops.vc20.expected"));
    CB_CHECK_EQ(vc20.agreed_file(), std::string("agreed.vc20.txt"));
});
