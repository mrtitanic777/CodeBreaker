// decompile/engine/small_blocks.hh: threads that end leave their memory to those after them, and a range that is used up stays used up.
#include "decompile/engine/small_blocks.hh"

#include <cstring>
#include <thread>
#include <utility>
#include <vector>

#include "core/testing.hpp"

namespace {

// Takes `count` blocks of several sizes, writes each whole, and gives them back; whether each held what was written.
bool use(int count, unsigned char mark) {
    std::vector<std::pair<unsigned char*, std::size_t>> blocks;
    for (int i = 0; i < count; ++i) {
        const std::size_t size = 16 + static_cast<std::size_t>(i % 5) * 200;
        auto* const p = static_cast<unsigned char*>(small_blocks::take(size));
        if (p == nullptr) return false;
        std::memset(p, mark, size);
        blocks.emplace_back(p, size);
    }
    bool same = true;
    for (const auto& [p, size] : blocks) {
        for (std::size_t i = 0; i < size; ++i) same = same && p[i] == mark;
        small_blocks::give(p);
    }
    return same;
}

CB_TEST("decompile.small_blocks.a_thread_uses_what_an_ended_one_left", [] {
    int right = 0;
    const auto one = [&](int i) { std::thread([&, i] { right += use(500, static_cast<unsigned char>(i)); }).join(); };
    one(1);
    const std::size_t before = small_blocks::range_used;
    for (int i = 2; i <= 100; ++i) one(i);
    CB_CHECK_EQ(right, 100);
    CB_CHECK(small_blocks::range_used - before <= 8 * small_blocks::kSpan);   // (other tests' threads may take some meanwhile)
});

CB_TEST("decompile.small_blocks.a_range_used_up_gives_nothing_out_again", [] {
    CB_CHECK(use(1, 1));
    const std::size_t before = small_blocks::range_used.exchange(small_blocks::kRange);
    std::size_t at = 0;
    int given = 0;
    for (int i = 0; i < 10000; ++i) given += small_blocks::next_span(at);
    const std::size_t after = small_blocks::range_used.exchange(before);
    CB_CHECK_EQ(given, 0);
    CB_CHECK_EQ(after, small_blocks::kRange);
});

}  // namespace
