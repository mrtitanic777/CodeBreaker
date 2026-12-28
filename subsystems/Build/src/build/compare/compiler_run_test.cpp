// Tests of the check of what our own 16-bit code does, and a fixed set of random programs run as that check runs them.
#include "build/compare/compiler_run.hpp"

#include <atomic>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

#include "build/long_routines16.hpp"
#include "core/parallel.hpp"
#include "core/testing.hpp"

namespace run = cb::build::compare;

CB_TEST("compiler_run.a_seed_gives_one_program", [] {
    const run::RandomProgram one = run::random_program(7), again = run::random_program(7), other = run::random_program(8);
    CB_CHECK_EQ(one.source, again.source);
    CB_CHECK(one.source != other.source);
    CB_CHECK(!one.calls.empty());
});

CB_TEST("compiler_run.our_code_gives_the_results_of_open_watcoms", [] {
    constexpr std::uint32_t kPrograms = 40;
    const std::vector<std::string> switches{"/AM /G2s /Oxs", "/AM /G2sw /Ox", "/AS /G3s /Oxs", "/AL /G2s /Oxs", "/AM /G0 /Oxs"};
    std::atomic<int> judged = 0;
    std::vector<std::string> wrong;
    std::mutex adding;
    cb::parallel::ThreadPool pool(4);
    cb::parallel::parallel_for(pool, kPrograms * switches.size(), [&](std::size_t i) {
        // (the later ones have functions as the C of a rebuilt module has them: that take their arguments off the stack, or have them in named registers)
        const auto seed = static_cast<std::uint32_t>(1 + i / switches.size() + (i / switches.size() < kPrograms / 2 ? 0 : 3'000'000));
        const run::Verdict v = run::difference(run::random_program(seed), switches[i % switches.size()]);
        if (v.not_judged.empty()) ++judged;
        if (v.differs.empty()) return;
        const std::lock_guard lock(adding);
        wrong.push_back(switches[i % switches.size()] + ", seed " + std::to_string(seed) + ":\n" + v.differs);
    });
    for (const std::string& w : wrong) std::cout << "  " << w;
    CB_CHECK(wrong.empty());
    CB_CHECK(judged > static_cast<int>(kPrograms * switches.size() * 9 / 10));
});

// (1486982: a parameter's first value is wanted after its second one was put where it arrived; the others: two values of a variable are the same, and
// have one place)
CB_TEST("compiler_run.programs_that_went_wrong_once_are_right", [] {
    struct Program {
        std::uint32_t seed;
        const char* switches;
    };
    for (const Program& p : {Program{1486982, "/AS /G3s /Oxs"}, Program{1512307, "/AM /G2s /Oxs"}, Program{1526234, "/AS /G0 /Ox"}}) {
        const run::Verdict v = run::difference(run::random_program(p.seed), p.switches);
        CB_CHECK_EQ(v.not_judged, "");
        CB_CHECK_EQ(v.differs, "");
    }
});

CB_TEST("compiler_run.the_long_routines_wanted_are_written", [] {
    const std::string source = cb::build::long_routines_source({"__aFlmul", "__aNFaldiv", "__U4D"}, true);
    CB_CHECK(source.find("_aFlmul") != std::string::npos);
    CB_CHECK(source.find("_aFlshl") == std::string::npos);
    CB_CHECK(cb::build::long_routines_missing({}).empty());
});
