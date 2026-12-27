#include "base/budget.hpp"

#include <algorithm>
#include <format>
#include "core/fs.hpp"
#include "core/testing.hpp"

using namespace cb;
using namespace cb::base;
using namespace std::chrono_literals;

namespace {

// The environment would override the limits: tests run with it clear.
struct CleanEnv {
    fs::ScopedEnv jobs{"CB_JOBS", std::nullopt};
    fs::ScopedEnv low{"CB_LOW_LOAD", std::nullopt};
    fs::ScopedEnv free_gb{"CB_MIN_FREE_GB", std::nullopt};
};

budget::Limits limits_in(const fs::ScopedTempDir& dir, int workers) {
    budget::Limits l;
    l.workers.workers = workers;
    l.min_free_gb = 0;
    l.slot_dir = dir.path() / "slots";
    return l;
}

}  // namespace

CB_TEST("base.budget.min_free_gb_is_the_setting_unless_the_environment_says", [] {
    CleanEnv env;
    budget::Limits l;
    l.min_free_gb = 6.5;
    CB_CHECK_EQ(budget::min_free_gb(l), 6.5);
    {
        fs::ScopedEnv set("CB_MIN_FREE_GB", "2.25");
        CB_CHECK_EQ(budget::min_free_gb(l), 2.25);
    }
    {
        fs::ScopedEnv junk("CB_MIN_FREE_GB", "lots");   // not a number: the setting stands
        CB_CHECK_EQ(budget::min_free_gb(l), 6.5);
    }
});

CB_TEST("base.budget.reserve_is_at_most_a_quarter_of_the_machine", [] {
    CleanEnv env;
    budget::Limits l;
    l.min_free_gb = 1e9;
    const auto total = budget::total_gb();
    CB_CHECK(total.has_value());
    CB_CHECK(*total > 0.5);
    CB_CHECK_EQ(budget::reserve_gb(l), *total / 4);
    l.min_free_gb = 0.25;
    CB_CHECK_EQ(budget::reserve_gb(l), std::min(0.25, *total / 4));   // (a machine with 1 GB has a little less than that)
});

CB_TEST("base.budget.memory_allows_counts_pieces_past_the_reserve", [] {
    CleanEnv env;
    budget::Limits l;
    l.min_free_gb = 0;
    const auto pieces = budget::memory_allows(l, 1);   // one megabyte each: more than any machine has fewer than
    CB_CHECK(pieces.has_value());
    CB_CHECK(*pieces > 100);
    l.min_free_gb = 1e9;   // the reserve is capped at a quarter of the machine, so something may be left or not
    const auto some = budget::memory_allows(l, 1);
    CB_CHECK(some.has_value());
    CB_CHECK(*some >= 0);
    CB_CHECK(*budget::memory_allows(l, 1 << 30) == 0);   // a piece bigger than any memory
});

CB_TEST("base.budget.wait_for_memory_returns_at_once_when_there_is_room_and_gives_up_when_there_is_none", [] {
    CleanEnv env;
    budget::Limits l;
    l.min_free_gb = 0;
    CB_CHECK_EQ(budget::wait_for_memory(l).count(), 0);
    CB_CHECK(budget::reserve_gb(budget::Limits{.min_free_gb = 1e9}) <= *budget::total_gb());   // (the setting never asks for more than the computer has)
    const fs::ScopedEnv never("CB_MIN_FREE_GB", "1000000000");   // never enough
    testing::CapturedStd cap;
    const auto waited = budget::wait_for_memory(l, "verify", 10ms, 35ms);
    CB_CHECK(waited >= 35ms);
    CB_CHECK(waited < 5s);
    CB_CHECK(cap.err().find("(waiting:") != std::string::npos);
    CB_CHECK(cap.err().find("- verify") != std::string::npos);
});

CB_TEST("base.budget.idle_cores_is_between_none_and_all", [] {
    const auto idle = budget::idle_cores(20ms);
    if (!idle) return;   // the system gave no reading
    CB_CHECK(*idle >= 0.0);
    CB_CHECK(*idle <= ::cb::parallel::cpu_count() + 0.5);
});

CB_TEST("base.budget.slots_hold_at_least_one_and_no_more_than_the_workers", [] {
    CleanEnv env;
    fs::ScopedTempDir dir("cbslots");
    budget::Slots s(limits_in(dir, 3), 100, 1, "test");
    CB_CHECK(s.count() >= 1);
    CB_CHECK(s.count() <= 3);
    CB_CHECK_EQ(s.count(), std::max(1, s.held()));
    CB_CHECK(s.held() >= 1);   // an empty temp folder: nothing else holds its slots
});

CB_TEST("base.budget.a_job_start_after_another_does_not_sample_the_processors_again", [] {
    CleanEnv env;
    fs::ScopedTempDir dir("cbslots");
    { budget::Slots first(limits_in(dir, 3), 100, 1, "test"); }   // (the first start takes the sample)
    const auto begin = std::chrono::steady_clock::now();
    for (int i = 0; i < 4; ++i) budget::Slots again(limits_in(dir, 3), 100, 1, "test");
    CB_CHECK(std::chrono::steady_clock::now() - begin < 800ms);   // four samples of 250 ms would take a second
});

CB_TEST("base.budget.a_running_job_grows_into_free_slots_up_to_the_workers", [] {
    CleanEnv env;
    fs::ScopedTempDir dir("cbslots");
    const budget::Limits l = limits_in(dir, 2);
    budget::Slots first(l, 1, 1);
    CB_CHECK_EQ(first.held(), 1);
    CB_CHECK(!first.grow(1e9));          // no processors that idle: stays as it is
    CB_CHECK_EQ(first.held(), 1);
    CB_CHECK(first.grow(0));
    CB_CHECK_EQ(first.count(), 2);
    CB_CHECK(!first.grow(0));            // every worker's slot is held
    CB_CHECK_EQ(first.held(), 2);
});

CB_TEST("base.budget.a_job_does_not_grow_into_a_slot_another_holds", [] {
    CleanEnv env;
    fs::ScopedTempDir dir("cbslots");
    const budget::Limits l = limits_in(dir, 2);
    budget::Slots mine(l, 1, 1);
    budget::Slots theirs(l, 1, 1);
    CB_CHECK_EQ(mine.held() + theirs.held(), 2);
    CB_CHECK(!mine.grow(0));
    CB_CHECK_EQ(mine.held(), 1);
});

CB_TEST("base.budget.a_slot_in_use_is_not_given_twice_and_is_given_back", [] {
    CleanEnv env;
    fs::ScopedTempDir dir("cbslots");
    const budget::Limits l = limits_in(dir, 1);   // one slot in all
    {
        budget::Slots first(l, 1, 1, "first");
        CB_CHECK_EQ(first.held(), 1);
        testing::CapturedStd cap;
        budget::Slots second(l, 1, 1, "second", 30ms, 10ms);   // none free: waits, then runs on one regardless
        CB_CHECK_EQ(second.held(), 0);
        CB_CHECK_EQ(second.count(), 1);
        // (and says who has the slot: this process, as `first`, and since when)
        CB_CHECK(cap.err().find(std::format("(waiting for a free slot - second; held by pid {} (first) since ", fs::process_id())) != std::string::npos);
    }
    budget::Slots again(l, 1, 1);   // the first went out of scope
    CB_CHECK_EQ(again.held(), 1);
});
