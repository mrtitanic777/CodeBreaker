// Tests of formats/rust_places.hpp: the source files a Rust program's own panics name.
#include "formats/rust_places.hpp"

#include "core/testing.hpp"

using namespace cb;
namespace pe = cb::formats::pe;
namespace rust = cb::formats::rust_places;

CB_TEST("formats.rust_places.a_program_names_the_files_its_functions_came_from", [] {
    const pe::Image image = pe::Image::open(testing::data_path("formats/testdata/language/rust_hello.exe"));
    const std::vector<rust::Place> places = rust::find(image);
    CB_CHECK(!places.empty());
    for (const rust::Place& p : places) CB_CHECK(p.file.ends_with(".rs") && p.line > 0 && p.column > 0);
    const std::vector<std::uint32_t> starts = image.x64_function_starts();
    const auto files = rust::files_of(image, places, {starts.begin(), starts.end()});
    CB_CHECK(!files.empty());
    for (const auto& [function, source] : files) CB_CHECK(!source.places.empty() && source.places.front().file == source.file);
});

CB_TEST("formats.rust_places.a_program_in_another_language_names_none", [] {
    CB_CHECK(rust::find(pe::Image::open(testing::data_path("formats/testdata/language/msvc_cpp_md.exe"))).empty());
});

CB_TEST("formats.rust_places.a_path_says_whose_it_is_and_stays_in_its_folder", [] {
    const std::string crate = "/home/me/.cargo/registry/src/index.crates.io-1949cf8c6b5b557f/png-0.17.16/src/filter.rs";
    const std::string standard = "/home/me/.rustup/toolchains/stable-x86_64/lib/rustlib/src/rust/library/core/src/str/mod.rs";
    CB_CHECK(rust::whose(crate) == rust::Whose::Library);
    CB_CHECK(rust::whose(standard) == rust::Whose::Standard);
    CB_CHECK(rust::whose("/rustc/0123abcd/library/alloc/src/vec/mod.rs") == rust::Whose::Standard);
    CB_CHECK(rust::whose("crates/calc/src/parser.rs") == rust::Whose::Program);
    CB_CHECK_EQ(rust::path_of(crate), std::string("library/png-0.17.16/src/filter.rs"));
    CB_CHECK_EQ(rust::path_of(standard), std::string("standard/core/src/str/mod.rs"));
    CB_CHECK_EQ(rust::path_of("/rustc/0123abcd/library/alloc/src/vec/mod.rs"), std::string("standard/alloc/src/vec/mod.rs"));
    CB_CHECK_EQ(rust::path_of("crates/calc/src/parser.rs"), std::string("crates/calc/src/parser.rs"));
    CB_CHECK_EQ(rust::path_of("src\\main.rs"), std::string("src/main.rs"));
    CB_CHECK_EQ(rust::path_of("src/../../src/net.rs"), std::string("src/net.rs"));
    CB_CHECK_EQ(rust::path_of("../../../C:/x/evil.rs"), std::string("C_/x/evil.rs"));
});
