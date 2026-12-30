// Random programs of each kind, whose results are known, run by our own compiler: by its front end, and in 16 bits as Open Watcom's front end reads them, too.
#include "build/compare/random_kinds.hpp"

#include <iostream>
#include <mutex>
#include <string>
#include <vector>

#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "core/testing.hpp"

namespace run = cb::build::compare;

namespace {

struct Lane {
    int word;
    std::string switches;
    run::MadeBy maker;
    bool whole = false;
    bool long_long = false;   // numbers of 8 bytes in 16-bit code: our own front end, for a 80386
};

std::vector<std::string> wrong_ones(const std::vector<Lane>& lanes, std::uint32_t programs) {
    constexpr std::size_t kKinds = run::kKindNames.size();
    std::vector<std::string> wrong;
    std::mutex adding;
    cb::parallel::ThreadPool pool(4);
    cb::parallel::parallel_for(pool, lanes.size() * kKinds * programs, [&](std::size_t i) {
        const Lane& lane = lanes[i % lanes.size()];
        const std::size_t kind = i / lanes.size() % kKinds;
        const auto seed = static_cast<std::uint32_t>(1 + i / lanes.size() / kKinds + 100 * (i % lanes.size()));
        const cb::fs::ScopedTempDir folder("cbkind");
        const std::string said = run::wrong_in(run::random_kind(seed, static_cast<run::Kind>(kind), lane.word, false, lane.long_long), lane.word, lane.switches, lane.maker, folder.path(), {}, lane.whole);
        if (said.empty()) return;
        const std::lock_guard lock(adding);
        wrong.push_back(std::string(run::kKindNames[kind]) + ", " + std::to_string(8 * lane.word) + " bits, " + lane.switches + ", seed " + std::to_string(seed) + ":\n" + said);
    });
    for (const std::string& w : wrong) std::cout << "  " << w;
    return wrong;
}

}  // namespace

CB_TEST("random_kinds.a_seed_gives_one_program", [] {
    const run::KindProgram one = run::random_kind(7, run::Kind::Records, 2), again = run::random_kind(7, run::Kind::Records, 2);
    CB_CHECK_EQ(one.source, again.source);
    CB_CHECK(one.expected == again.expected);
    CB_CHECK_EQ(one.calls.size(), one.expected.size());
    CB_CHECK(one.source != run::random_kind(8, run::Kind::Records, 2).source);
    CB_CHECK(one.source != run::random_kind(7, run::Kind::Records, 4).source);
});

CB_TEST("random_kinds.16_bit_code_gives_what_the_programs_say", [] {
    CB_CHECK(wrong_ones({{2, "/AM /G2s /Ox /Ob2", run::MadeBy::OwnFront}, {2, "/AS /G3s /O1", run::MadeBy::OwnFront, false, true}, {2, "/AL /G2s /Od", run::MadeBy::OwnFront}, {2, "/AM /G2s /Oxs", run::MadeBy::Own}}, 3).empty());
});

CB_TEST("random_kinds.32_bit_code_gives_what_the_programs_say", [] {
    CB_CHECK(wrong_ones({{4, "/O1 /Ob1", run::MadeBy::OwnFront}, {4, "/O2 /Ob2", run::MadeBy::OwnFront}, {4, "/Od", run::MadeBy::OwnFront}, {4, "/O1", run::MadeBy::OwnFront, true}}, 3).empty());
});

// Branches whose ends are nearly the same: of 300 of these programs, 8 were wrong while the ends of branches were joined that were only alike.
CB_TEST("random_kinds.ends_that_are_nearly_the_same", [] {
    for (const std::uint32_t seed : {61U, 70U, 79U}) {
        const cb::fs::ScopedTempDir folder("cbkind");
        CB_CHECK_EQ(run::wrong_in(run::random_kind(seed, run::Kind::Endings, 4), 4, "/O1", run::MadeBy::OwnFront, folder.path()), std::string());
    }
});

// A goto past the test of a switch that nothing comes back to: its cases are left out, and the generator looked for them.
CB_TEST("random_kinds.a_switch_whose_test_is_not_come_to", [] {
    const cb::fs::ScopedTempDir folder("cbkind");
    CB_CHECK_EQ(run::wrong_in(run::random_kind(2080, run::Kind::Jumps, 4), 4, "/O2", run::MadeBy::OwnFront, folder.path()), std::string());
});

// A long that was stored and compared in the very next step lost its high half in the code for the 80386: 86 of 1500 of these programs were wrong.
CB_TEST("random_kinds.a_long_that_is_stored_and_compared", [] {
    for (const auto& [seed, switches] : {std::pair{1024U, "/AMw /G3s /Ox"}, std::pair{11011U, "/AMw /G3s /Osh"}}) {
        const cb::fs::ScopedTempDir folder("cbkind");
        CB_CHECK_EQ(run::wrong_in(run::random_kind(seed, run::Kind::Longs, 2, true), 2, switches, run::MadeBy::OwnFront, folder.path()), std::string());
    }
});
