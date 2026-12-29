// The programs' allocator (app/Windows/allocator_main.cpp and allocator32_main.cpp; elsewhere the system's own): blocks of threads that ended are
// used again, and never two at a time for the same memory.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

#include "core/testing.hpp"

namespace {

struct AllocatorPiece {
    std::unique_ptr<unsigned char[]> bytes;
    std::size_t size = 0;
    unsigned char mark = 0;
};

// Blocks of every pooled size, each filled with its own mark.
std::vector<AllocatorPiece> allocator_pieces(unsigned char mark) {
    std::vector<AllocatorPiece> out;
    for (int turn = 0; turn < 8; ++turn)
        for (std::size_t size = 8; size <= 520; size += 16) {
            AllocatorPiece p{std::make_unique<unsigned char[]>(size), size, mark};
            std::memset(p.bytes.get(), mark, size);
            out.push_back(std::move(p));
        }
    // (and larger ones, which the 32-bit programs' allocator keeps as well: a class's last size and the next one's first)
    for (std::size_t size = 640; size <= std::size_t(2) << 20; size = size * 5 / 3)
        for (const std::size_t n : {size, size + 1}) {
            AllocatorPiece p{std::make_unique<unsigned char[]>(n), n, mark};
            std::memset(p.bytes.get(), mark, n);
            out.insert(out.begin(), std::move(p));   // (the first half is what a thread hands over)
        }
    return out;
}

bool allocator_intact(const std::vector<AllocatorPiece>& all) {
    return std::all_of(all.begin(), all.end(), [](const AllocatorPiece& p) {
        return std::all_of(p.bytes.get(), p.bytes.get() + p.size, [&](unsigned char b) { return b == p.mark; });
    });
}

}  // namespace

CB_TEST("app.allocator.blocks_of_threads_that_ended_are_whole_when_used_again", [] {
    constexpr std::size_t kThreads = 4;
    for (int round = 0; round < 100; ++round) {
        // each thread frees half of what it makes and hands the rest over: its blocks are freed by a thread that is not theirs
        std::vector<std::vector<AllocatorPiece>> handed(kThreads);
        std::vector<std::thread> threads;
        for (std::size_t i = 0; i < kThreads; ++i)
            threads.emplace_back([&handed, i] {
                std::vector<AllocatorPiece> mine = allocator_pieces(static_cast<unsigned char>(i + 1));
                mine.resize(mine.size() / 2);
                handed[i] = std::move(mine);
            });
        for (std::thread& t : threads) t.join();
        const std::vector<AllocatorPiece> here = allocator_pieces(0xEE);
        for (const std::vector<AllocatorPiece>& h : handed) CB_CHECK(!h.empty() && allocator_intact(h));
        CB_CHECK(allocator_intact(here));
    }
});
