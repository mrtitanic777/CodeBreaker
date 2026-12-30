#include "decompile/cpp_check.hpp"

#include "core/fs.hpp"
#include "core/testing.hpp"

namespace {

using namespace cb::decompile;

// The identity keys a kept verdict: it names what reads the program, and the same machine gives the same name twice.
CB_TEST("decompile.cpp_check.the_compiler_identity_is_stable_and_names_its_kind", [] {
    const std::string x64 = cpp_check::compiler_identity(false);
    CB_CHECK(!x64.empty());
    CB_CHECK_EQ(x64, cpp_check::compiler_identity(false));
    CB_CHECK(x64 == "none" || x64.starts_with("msvc|") || x64.starts_with("clang|"));
    const std::string x86 = cpp_check::compiler_identity(true);
    CB_CHECK(x86 == "none" || x86.starts_with("msvc|"));   // (clang does not read the 32-bit program)
});

// A compiler that ran out of memory over one unit says nothing of that unit's errors: the text was not read, whatever the other units' lines say.
CB_TEST("decompile.cpp_check.a_unit_that_was_not_read_is_told_from_one_with_errors", [] {
    CB_CHECK(!cpp_check::says_unread(""));
    CB_CHECK(!cpp_check::says_unread("part0.cpp\npart0.cpp(12): error C2065: 'x': undeclared identifier\n"));
    CB_CHECK(!cpp_check::says_unread("part0.cpp(99): fatal error C1003: error count exceeds 100; stopping compilation\n"));
    CB_CHECK(!cpp_check::says_unread("part0.cpp(7): fatal error C1075: '{': no matching token found\n"));   // (the text's own fault, at its line)
    CB_CHECK(cpp_check::says_unread("part0.cpp(12): error C2065: 'x': undeclared identifier\nc1xx: fatal error C1060: compiler is out of heap space\n"));
    CB_CHECK(cpp_check::says_unread("c1xx: fatal error C1083: Cannot open source file: 'part3.cpp': No such file or directory\n"));
    CB_CHECK(cpp_check::says_unread("cl : Command line error D8040 : error creating or communicating with child process\n"));
});

// Visual Studio's own batch file is asked where the compiler is once: what it said is kept beside the check, and the next check starts the compiler itself.
CB_TEST("decompile.cpp_check.names_the_line_of_an_error_and_asks_visual_studio_once", [] {
    if (!cpp_check::compiler_identity(true).starts_with("msvc|")) throw cb::testing::Skipped("needs Visual C++");
    const cb::fs::ScopedTempDir work("cpp-check");
    const cpp_check::Verdict bad = cpp_check::check("#include <windows.h>\nint f(HWND w) { return IsWindow(w); }\nint g() { return missing; }\n", true, work.path());
    CB_CHECK(bad.ran && bad.complete && !bad.unread);
    CB_CHECK_EQ(bad.error_lines.size(), std::size_t{1});
    if (!bad.error_lines.empty()) CB_CHECK_EQ(bad.error_lines[0], std::size_t{3});
    CB_CHECK(std::filesystem::is_regular_file(work.path() / "vcvars32.txt"));
    std::filesystem::remove(work.path() / "vcvars32-ask.cmd");
    const cpp_check::Verdict good = cpp_check::check("int f(void) { int class = 1; return class; }\n", true, work.path(), true);   // (C, where `class` is a name)
    CB_CHECK(good.ran && good.complete && !good.unread && good.error_lines.empty());
    CB_CHECK(!std::filesystem::exists(work.path() / "vcvars32-ask.cmd"));
});

// With a cache the answer is there, for the folder of the check goes with the program.
CB_TEST("decompile.cpp_check.what_visual_studio_said_is_in_the_cache", [] {
    if (!cpp_check::compiler_identity(false).starts_with("msvc|")) throw cb::testing::Skipped("needs Visual C++");
    const cb::fs::ScopedTempDir work("cpp-check");
    cb::base::cache::Config config;
    config.state_dir = work.path() / "cache";
    config.shared_dir = work.path() / "shared";
    cb::base::cache::Cache cache(config);
    cache.declare_kind(cpp_check::kVisualStudio, {.scope = cb::base::cache::Scope::State, .generation = "1"});
    CB_CHECK(cpp_check::check("int f() { return 1; }\n", false, work.path() / "a", false, &cache).ran);
    CB_CHECK(!std::filesystem::exists(work.path() / "a" / "vcvars64.txt"));
    CB_CHECK_EQ(cache.stats().size(), std::size_t{1});
});

}  // namespace
