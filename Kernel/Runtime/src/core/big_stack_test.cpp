#include "core/big_stack.hpp"

#include <atomic>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "core/testing.hpp"

using namespace cb;

namespace {

// a recursion far deeper than a default thread stack holds (about 100 bytes a frame, 400,000 deep: 40 MB)
std::size_t depth(std::size_t n) {
    volatile char pad[64];
    pad[0] = static_cast<char>(n);
    return n == 0 ? 0 : 1 + depth(n - 1) + (pad[0] & 0);
}

}  // namespace

CB_TEST("core.big_stack.returns_values_many_times", [] {
    for (int i = 0; i < 200; ++i) {
        CB_CHECK_EQ(run_on_big_stack([i] { return i * 3; }), i * 3);
        CB_CHECK_EQ(run_on_big_stack([i] { return std::to_string(i); }), std::to_string(i));
    }
    int side = 0;
    run_on_big_stack([&] { side = 7; });
    CB_CHECK_EQ(side, 7);
});

CB_TEST("core.big_stack.carries_exceptions_back", [] {
    for (int i = 0; i < 200; ++i) {
        CB_CHECK_THROWS_AS(std::runtime_error, run_on_big_stack([] { throw std::runtime_error("deep"); }));
        CB_CHECK_THROWS_AS(std::logic_error, run_on_big_stack([]() -> int { throw std::logic_error("deep"); }));
    }
    try {
        run_on_big_stack([] { throw std::runtime_error("message kept"); });
        CB_CHECK(false);
    } catch (const std::runtime_error& e) {
        CB_CHECK_EQ(std::string(e.what()), "message kept");
    }
    CB_CHECK_EQ(run_on_big_stack([] { return 5; }), 5);   // still usable after a throw
});

CB_TEST("core.big_stack.deep_recursion", [] {
    CB_CHECK_EQ(run_on_big_stack([] { return depth(400000); }), std::size_t{400000});
});

CB_TEST("core.big_stack.nested_and_many_threads", [] {
    CB_CHECK_EQ(run_on_big_stack([] { return run_on_big_stack([] { return 11; }) + 1; }), 12);
    std::atomic<int> sum{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t)
        threads.emplace_back([&] {
            for (int i = 0; i < 25; ++i) sum += run_on_big_stack([] { return 1; });
        });
    for (auto& th : threads) th.join();
    CB_CHECK_EQ(sum.load(), 200);
});
