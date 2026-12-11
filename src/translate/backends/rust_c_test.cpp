// Tests of the Rust back end's C rule set (rust_c): the C programs of translate/testdata/c_native, read by clang and lowered to L2, written as Rust, built with
// rustc (warnings denied) and run beside the same program built by clang as C -- what they print and their exit code must be the same. Unions and a pointer cast,
// which the Go back end refuses, are written here (Rust holds raw pointers and unions). Where the machine has no rustc or no clang the tests do nothing.
#include <iostream>

#include "core/testing.hpp"
#include "core/tools.hpp"
#include "translate/backends/c_native_kit.hpp"
#include "translate/backends/rust.hpp"

namespace {

namespace kit = cb::translate::backends::c_native_kit;
namespace rust = cb::translate::backends::rust;
namespace stdfs = std::filesystem;

// Counts the test as skipped when rustc and clang are not both here.
void rct_need() {
    std::error_code ec;
    const bool can_run = cb::tools::find(cb::tools::Program::rustc).has_value() && kit::clang().has_value() && (kit::clang()->is_relative() || stdfs::exists(*kit::clang(), ec));
    if (!can_run) throw cb::testing::Skipped("needs rustc and clang");
}

void rct_agrees(const std::string& name) {
    rct_need();
    const stdfs::path work = kit::work_dir("rust-c-" + name);
    const kit::Run ref = kit::reference(name, work);
    CB_CHECK(ref.ok);
    if (!ref.ok) {
        std::cerr << name << ": reference: " << ref.why << std::endl;
        return;
    }
    cb::Arena arena;
    std::vector<cb::translate::ir::Node*> units = {kit::lower(arena, name)};
    const rust::Built built = rust::build(arena, units, work / "rust");
    CB_CHECK(built.exe.has_value());
    if (!built.exe) {
        std::cerr << name << ": " << built.why << std::endl;
        return;
    }
    const kit::Run got = kit::run_exe(*built.exe);
    CB_CHECK(got.ok);
    CB_CHECK_EQ(got.out, ref.out);
    CB_CHECK_EQ(got.code, ref.code);
    if (got.out != ref.out) std::cerr << name << ": Rust printed\n" << got.out << "C printed\n" << ref.out << std::endl;
    std::error_code ec;
    stdfs::remove_all(work, ec);
}

}  // namespace

CB_TEST("translate.rust_c.the_c_front_end_unit_is_the_c_rule_set", [] {
    rct_need();
    cb::Arena arena;
    std::vector<cb::translate::ir::Node*> units = {kit::lower(arena, "hello")};
    CB_CHECK_EQ(rust::source_language(units), "c");
});

CB_TEST("translate.rust_c.hello", [] { rct_agrees("hello"); });
CB_TEST("translate.rust_c.integer_widths_wrap_and_print_as_c_does", [] { rct_agrees("ints"); });
CB_TEST("translate.rust_c.arrays_strings_and_pointer_arithmetic", [] { rct_agrees("arrays"); });
CB_TEST("translate.rust_c.structs_pointers_and_malloc", [] { rct_agrees("structs"); });
CB_TEST("translate.rust_c.switch_fallthrough_do_while_goto_and_comma", [] { rct_agrees("control"); });
CB_TEST("translate.rust_c.floating_point_and_the_math_library", [] { rct_agrees("floats"); });
CB_TEST("translate.rust_c.statics_enums_function_pointers_and_recursion", [] { rct_agrees("funcs"); });
CB_TEST("translate.rust_c.a_union_is_written", [] { rct_agrees("union_refused"); });
CB_TEST("translate.rust_c.a_pointer_cast_is_written", [] { rct_agrees("castptr_refused"); });
CB_TEST("translate.rust_c.gotos_forward_and_backward_cleanup_labels", [] { rct_agrees("gotos"); });
