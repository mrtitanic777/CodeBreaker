#include "decompile/cpp_check.hpp"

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

}  // namespace
