// engine/judge_crash_test.cpp -- what a crashed judge left is kept, and no more than the last three crashes.
#include "engine/judge_crash.hpp"

#include <chrono>
#include <string>

#include "core/fs.hpp"
#include "core/testing.hpp"

using namespace cb;

CB_TEST("engine.judge_crash.the_last_three_are_kept_and_named", [] {
    const fs::ScopedTempDir dir{"cb-judge-crash-test"};
    const std::filesystem::path hand = dir.path() / "hand", state = dir.path() / "state", place = state / "judge_crashes";
    std::filesystem::create_directories(hand);
    fs::write_text(hand / "steps.txt", "2 1 2\n");
    CB_CHECK_EQ(engine::keep_crashes(hand, state), std::string());   // no crash: nothing is made
    CB_CHECK(!std::filesystem::exists(state));
    CB_CHECK_EQ(engine::keep_crashes(dir.path() / "none", state), std::string());
    const auto now = std::filesystem::file_time_type::clock::now();
    for (int i = 1; i <= 5; ++i) {
        const std::string name = "crash-" + std::to_string(100 - i);
        for (const char* kind : {".dmp", ".txt"}) {
            fs::write_text(hand / (name + kind), name);
            std::filesystem::last_write_time(hand / (name + kind), now + std::chrono::seconds(i));
        }
        CB_CHECK_EQ(engine::keep_crashes(hand, state), fs::to_text(place / (name + ".txt")));
        CB_CHECK(!std::filesystem::exists(hand / (name + ".dmp")));
    }
    for (int i = 1; i <= 5; ++i)
        for (const char* kind : {".dmp", ".txt"}) CB_CHECK_EQ(std::filesystem::exists(place / ("crash-" + std::to_string(100 - i) + kind)), i > 2);
    CB_CHECK(std::filesystem::exists(hand / "steps.txt"));
});
