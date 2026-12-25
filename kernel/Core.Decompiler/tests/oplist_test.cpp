// The decompiler core's list of PcodeOps (decompile/engine/core/cpp/oplist.hh) in place of std::list: the same work done on both must
// leave the same entries, read forwards and backwards, and an iterator to an entry must stay good while others come and go.
#include <algorithm>
#include <iterator>
#include <list>
#include <random>
#include <type_traits>
#include <vector>

#include "core/testing.hpp"
#include "decompile/engine/core/cpp/oplist.hh"

namespace cb {
namespace {

using Ours = ghidra::linkedlist<int>;
using Standard = std::list<int>;

static_assert(std::is_same_v<ghidra::list<ghidra::PcodeOp*>, ghidra::linkedlist<ghidra::PcodeOp*>>);
static_assert(std::is_same_v<ghidra::list<int>, std::list<int>>);

bool same(const Ours& ours, const Standard& standard) {
    return std::equal(ours.begin(), ours.end(), standard.begin(), standard.end()) &&
           std::equal(ours.rbegin(), ours.rend(), standard.rbegin(), standard.rend()) && ours.size() == standard.size() &&
           ours.empty() == standard.empty();
}

CB_TEST("decompile.oplist.does_what_the_standard_list_does", [] {
    std::mt19937 random(28);
    Ours ours[2];
    Standard standard[2];
    std::size_t wrong = 0;
    for (int step = 0; step < 20000; ++step) {
        const std::size_t which = random() % 2;
        Ours& a = ours[which];
        Standard& b = standard[which];
        const std::size_t size = b.size();
        const auto place = [&](std::size_t most) { return static_cast<std::ptrdiff_t>(random() % (most + 1)); };
        switch (random() % 8) {
            case 0: a.push_back(step); b.push_back(step); break;
            case 1: a.push_front(step); b.push_front(step); break;
            case 2:
            case 3: {
                const std::ptrdiff_t at = place(size);
                const auto x = a.insert(std::next(a.begin(), at), step);
                b.insert(std::next(b.begin(), at), step);
                wrong += *x != step;
                break;
            }
            case 4:
            case 5: {
                if (size == 0) break;
                const std::ptrdiff_t at = place(size - 1);
                const auto x = a.erase(std::next(a.begin(), at));
                const auto y = b.erase(std::next(b.begin(), at));
                wrong += (x == a.end()) != (y == b.end()) || (y != b.end() && *x != *y);
                break;
            }
            case 6: {  // a stretch of one list into the other, or to another place in the same one outside the stretch
                std::ptrdiff_t first = place(size), last = place(size);
                if (first > last) std::swap(first, last);
                const std::size_t to = random() % 2;
                std::ptrdiff_t before = place(standard[to].size());
                if (to == which && before >= first && before < last) before = last;
                ours[to].splice(std::next(ours[to].begin(), before), a, std::next(a.begin(), first), std::next(a.begin(), last));
                standard[to].splice(std::next(standard[to].begin(), before), b, std::next(b.begin(), first), std::next(b.begin(), last));
                break;
            }
            default:
                if (random() % 100 == 0) { a.clear(); b.clear(); }
                break;
        }
        if (!b.empty()) wrong += a.front() != b.front() || a.back() != b.back();
        if (step % 16 == 0) wrong += !same(ours[0], standard[0]) || !same(ours[1], standard[1]);
    }
    CB_CHECK_EQ(wrong, std::size_t{0});
});

CB_TEST("decompile.oplist.an_iterator_outlives_changes_around_it", [] {
    Ours list, other;
    for (int i = 0; i < 5; ++i) list.push_back(i);
    const Ours::iterator two = std::next(list.begin(), 2);
    list.erase(std::prev(two));
    list.erase(std::next(two));
    list.push_front(9);
    other.splice(other.end(), list, two, std::next(two));
    CB_CHECK_EQ(*two, 2);
    CB_CHECK(two == other.begin() && std::next(two) == other.end());
    CB_CHECK(same(list, {9, 0, 4}));
});

}  // namespace
}  // namespace cb
