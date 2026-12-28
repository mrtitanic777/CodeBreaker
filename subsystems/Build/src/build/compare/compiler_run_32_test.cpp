#include "build/compare/compiler_run_32.hpp"

#include "core/testing.hpp"

using namespace cb::build::compare;

// What the code of our 32-bit compiler does is what Open Watcom's own does: every level of C, for size and for speed.
CB_TEST("build.compare.compiler_run_32.random_functions", [] {
    for (int level = 0; level <= static_cast<int>(kLastLevel); ++level)
        for (const std::string_view switches : {"/O1", "/O2"}) {
            const RandomFunctions program = random_functions(100 + static_cast<std::uint32_t>(level), static_cast<Level>(level));
            const Verdict said = difference_32(program, switches, MadeBy::OpenWatcom);
            CB_CHECK_EQ(said.differs, std::string());
        }
});
