// Tests of the Go back end's C rule set (go_c): the C programs of translate/testdata/c_native, read by clang and lowered to L2, written as Go, built with go and run
// beside the same program built by clang as C -- what they print and their exit code must be the same -- and the programs it refuses (a union, a pointer cast)
// with the reason. Where the machine has no go or no clang the tests do nothing.
#include <iostream>

#include "core/testing.hpp"
#include "core/tools.hpp"
#include "translate/backends/c_native_kit.hpp"
#include "translate/backends/go.hpp"

namespace {

namespace kit = cb::translate::backends::c_native_kit;
namespace go = cb::translate::backends::go;
namespace stdfs = std::filesystem;

// Counts the test as skipped when Go and clang are not both here.
void gct_need() {
    std::error_code ec;
    const bool can_run = cb::tools::find(cb::tools::Program::go).has_value() && kit::clang().has_value() && (kit::clang()->is_relative() || stdfs::exists(*kit::clang(), ec));
    if (!can_run) throw cb::testing::Skipped("needs Go and clang");
}

void gct_agrees(const std::string& name) {
    gct_need();
    const stdfs::path work = kit::work_dir("go-c-" + name);
    const kit::Run ref = kit::reference(name, work);
    CB_CHECK(ref.ok);
    if (!ref.ok) {
        std::cerr << name << ": reference: " << ref.why << std::endl;
        return;
    }
    cb::Arena arena;
    std::vector<cb::translate::ir::Node*> units = {kit::lower(arena, name)};
    const go::Built built = go::build(arena, units, work / "go");
    CB_CHECK(built.exe.has_value());
    if (!built.exe) {
        std::cerr << name << ": " << built.why << std::endl;
        return;
    }
    const kit::Run got = kit::run_exe(*built.exe);
    CB_CHECK(got.ok);
    CB_CHECK_EQ(got.out, ref.out);
    CB_CHECK_EQ(got.code, ref.code);
    if (got.out != ref.out) std::cerr << name << ": Go printed\n" << got.out << "C printed\n" << ref.out << std::endl;
    std::error_code ec;
    stdfs::remove_all(work, ec);
}

void gct_refuses(const std::string& name, const std::string& reason) {
    gct_need();
    cb::Arena arena;
    std::vector<cb::translate::ir::Node*> units = {kit::lower(arena, name)};
    const stdfs::path work = kit::work_dir("go-c-" + name);
    const go::Built built = go::build(arena, units, work / "go");
    CB_CHECK(!built.exe.has_value());
    CB_CHECK(built.why.find("Decline") != std::string::npos && built.why.find(reason) != std::string::npos);
    if (built.why.find(reason) == std::string::npos) std::cerr << name << ": " << built.why << std::endl;
    std::error_code ec;
    stdfs::remove_all(work, ec);
}

}  // namespace

CB_TEST("translate.go_c.the_c_front_end_unit_is_the_c_rule_set", [] {
    gct_need();
    cb::Arena arena;
    std::vector<cb::translate::ir::Node*> units = {kit::lower(arena, "hello")};
    CB_CHECK_EQ(go::source_language(units), "c");
});

CB_TEST("translate.go_c.hello", [] { gct_agrees("hello"); });
CB_TEST("translate.go_c.integer_widths_wrap_and_print_as_c_does", [] { gct_agrees("ints"); });
CB_TEST("translate.go_c.arrays_strings_and_pointers_that_are_indexed", [] { gct_agrees("arrays"); });
CB_TEST("translate.go_c.structs_pointers_to_one_object_and_malloc", [] { gct_agrees("structs"); });
CB_TEST("translate.go_c.switch_fallthrough_do_while_goto_and_comma", [] { gct_agrees("control"); });
CB_TEST("translate.go_c.floating_point_and_the_math_library", [] { gct_agrees("floats"); });
CB_TEST("translate.go_c.statics_enums_function_pointers_and_recursion", [] { gct_agrees("funcs"); });
CB_TEST("translate.go_c.a_union_is_refused", [] { gct_refuses("union_refused", "union"); });
CB_TEST("translate.go_c.a_pointer_cast_is_refused", [] { gct_refuses("castptr_refused", "pointer cast"); });
CB_TEST("translate.go_c.gotos_forward_and_backward_cleanup_labels", [] { gct_agrees("gotos"); });
