// Tests of the test framework's skips (core/testing.hpp): opt_in and require say why a test did not run, and of which kind.
#include "core/testing.hpp"

#include <set>

#include "core/fs.hpp"

namespace cb::testing {
const std::set<std::string>& kept_outside_list();
std::filesystem::path missing_area_path(std::string_view relative);   // (core/migrated_areas.inc)
}  // namespace cb::testing

namespace ct = cb::testing;

namespace {

// The kind and reason of the Skipped that `f` throws; "" when it throws none.
template <class F>
std::pair<ct::SkipKind, std::string> skip_of(F f) {
    try {
        f();
    } catch (const ct::Skipped& s) {
        return {s.kind, s.what()};
    }
    return {ct::SkipKind::Missing, ""};
}

}  // namespace

CB_TEST("core.testing.opt_in_skips_until_its_variable_is_set", [] {
    {
        cb::fs::ScopedEnv unset("CB_TEST_OPT_IN_PROBE", std::nullopt);
        const auto [kind, reason] = skip_of([] { (void)ct::opt_in("CB_TEST_OPT_IN_PROBE", "a folder of programs"); });
        CB_CHECK(kind == ct::SkipKind::OptIn);
        CB_CHECK(reason.find("CB_TEST_OPT_IN_PROBE") != std::string::npos);
        CB_CHECK(reason.find("a folder of programs") != std::string::npos);
    }
    {
        cb::fs::ScopedEnv set("CB_TEST_OPT_IN_PROBE", "here");
        CB_CHECK_EQ(ct::opt_in("CB_TEST_OPT_IN_PROBE", "x"), std::string("here"));
    }
});

CB_TEST("core.testing.require_skips_as_missing_and_names_the_path", [] {
    const std::filesystem::path nowhere = cb::fs::from_text(ct::rooted("no/such/corpus"));
    const auto [kind, reason] = skip_of([&] { (void)ct::require(nowhere, "the test corpus"); });
    CB_CHECK(kind == ct::SkipKind::Missing);
    CB_CHECK(reason.find("the test corpus") != std::string::npos);
    const std::filesystem::path here = ct::data_path("core");
    CB_CHECK(ct::require(here, "src/core") == here);
});

CB_TEST("core.testing.a_bare_skip_is_missing", [] {
    const auto [kind, reason] = skip_of([] { throw ct::Skipped("needs a tool"); });
    CB_CHECK(kind == ct::SkipKind::Missing);
    CB_CHECK_EQ(reason, std::string("needs a tool"));
});

CB_TEST("core.testing.required_inputs_name_the_skips_that_fail", [] {
    const auto required = ct::required_inputs(" a JDK ,, the .NET SDK,");
    CB_CHECK_EQ(required.size(), std::size_t(2));
    CB_CHECK(ct::skip_is_required("needs a JDK (java and javac)", required));
    CB_CHECK(ct::skip_is_required("Needs THE .net sdk", required));
    CB_CHECK(!ct::skip_is_required("needs clang", required));
    CB_CHECK(ct::required_inputs("").empty());
    CB_CHECK(!ct::skip_is_required("needs a JDK", ct::required_inputs("")));
});

// A file kept outside the repository is looked for where the list has it, on a machine without it too: a test that needs it is
// skipped there. (Its area may span components: "build" is the kernel's build tools and the Build subsystem.)
CB_TEST("core.testing.a_missing_file_kept_outside_is_looked_for_where_the_list_has_it", [] {
    const std::filesystem::path repository = std::filesystem::path(CB_SOURCE_DIR).parent_path();
    std::size_t in_components = 0;
    for (const std::string& kept : ct::kept_outside_list()) {
        const std::string name = ct::migrated_name(kept);
        if (name == kept || kept.find("/tests/") == std::string::npos) continue;   // (tools/tests' own: not read by an area's name)
        ++in_components;
        CB_CHECK_EQ(ct::missing_area_path(name).lexically_relative(repository).generic_string(), kept);
    }
    CB_CHECK(in_components > 50);
    CB_CHECK_EQ(ct::missing_area_path("build/testdata/no_such_file.bin").lexically_relative(repository).generic_string(),
                std::string("kernel/Core.BuildTools/tests/testdata/no_such_file.bin"));
});
