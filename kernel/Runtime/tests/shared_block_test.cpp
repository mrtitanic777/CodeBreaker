#include "core/shared_block.hpp"

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>

#include "core/testing.hpp"

namespace cb {
namespace {

std::vector<std::uint8_t> numbers(std::size_t count) {
    std::vector<std::uint8_t> v(count);
    for (std::size_t i = 0; i < count; ++i) v[i] = static_cast<std::uint8_t>(i * 7);
    return v;
}

// (two runs of the tests at once are two processes that would share)
std::string of_this_run(const char* name) { return std::string(name) + std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count()); }

CB_TEST("core.shared_block.it_is_made_once_and_gone_with_its_last_user", [] {
    const std::string name = of_this_run("test-once-");
    CB_CHECK(SharedBlock::find(name) == nullptr);
    int made = 0;
    auto make = [&] {
        ++made;
        return numbers(100'000);
    };
    auto first = SharedBlock::find_or_make(name, make);
    CB_CHECK_EQ(first->size(), 100'000u);
    CB_CHECK(std::vector<std::uint8_t>(first->data(), first->data() + first->size()) == numbers(100'000));
    CB_CHECK_EQ(reinterpret_cast<std::uintptr_t>(first->data()) % 16, 0u);
    if (first->shared()) {
        auto second = SharedBlock::find_or_make(name, make);
        CB_CHECK_EQ(made, 1);
        CB_CHECK(second->shared());
        first.reset();
        CB_CHECK_EQ(second->data()[1000], static_cast<std::uint8_t>(7000));   // (the one who made it need not stay)
        CB_CHECK(SharedBlock::find(name) != nullptr);
        second.reset();
    }
    first.reset();
    CB_CHECK(SharedBlock::find(name) == nullptr);
});

CB_TEST("core.shared_block.many_who_ask_at_once_get_one", [] {
    const std::string name = of_this_run("test-many-");
    std::atomic<int> made = 0;
    std::vector<std::shared_ptr<const SharedBlock>> got(8);
    std::vector<std::thread> askers;
    for (auto& g : got)
        askers.emplace_back([&] {
            g = SharedBlock::find_or_make(name, [&] {
                ++made;
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                return numbers(5000);
            });
        });
    for (std::thread& t : askers) t.join();
    for (const auto& g : got) CB_CHECK_EQ(g->data()[4999], static_cast<std::uint8_t>(4999 * 7));
    if (got[0]->shared()) CB_CHECK_EQ(made.load(), 1);
});

CB_TEST("core.shared_block.one_that_cannot_be_made_stops_nobody_else", [] {
    const std::string name = of_this_run("test-fails-");
    CB_CHECK_THROWS_AS(std::runtime_error, SharedBlock::find_or_make(name, []() -> std::vector<std::uint8_t> { throw std::runtime_error("no"); }));
    CB_CHECK_EQ(SharedBlock::find_or_make(name, [] { return std::vector<std::uint8_t>{}; })->size(), 0u);
});

}  // namespace
}  // namespace cb
