// A sort that leaves what counts as equal in the order in which LINK 2.50 leaves it: files are the same only when equal things stand the same way.
#pragma once

#include <cstddef>
#include <utility>
#include <vector>

namespace cb::build::linking {

// `compare(a, b)`: less than 0, 0 or more than 0, as a goes before b, with it or behind it.
template <typename T, typename Compare>
void quick_sort(std::vector<T>& all, const Compare& compare) {
    constexpr std::size_t kFew = 8;
    const auto order = [&](std::size_t a, std::size_t b) { return compare(all[a], all[b]); };
    const auto change = [&](std::size_t a, std::size_t b) {
        if (a != b) std::swap(all[a], all[b]);
    };
    std::vector<std::pair<std::size_t, std::size_t>> parts;             // from, to behind the last
    parts.emplace_back(0, all.size());
    while (!parts.empty()) {
        const auto [begin, end] = parts.back();
        parts.pop_back();
        if (end - begin <= kFew) {                                      // the largest goes to the end, then the largest of the rest
            for (std::size_t last = end; last > begin + 1; --last) {
                std::size_t largest = begin;
                for (std::size_t i = begin + 1; i < last; ++i)
                    if (order(i, largest) > 0) largest = i;
                change(largest, last - 1);
            }
            continue;
        }
        std::size_t middle = begin + (end - begin) / 2;
        if (order(begin, middle) > 0) change(begin, middle);
        if (order(begin, end - 1) > 0) change(begin, end - 1);
        if (order(middle, end - 1) > 0) change(middle, end - 1);
        std::size_t low = begin, high = end - 1;                        // both ends are on their right sides already
        for (;;) {
            do ++low;
            while (low < end && order(low, middle) <= 0);
            do --high;
            while (high > middle && order(high, middle) > 0);
            if (high < low) break;
            change(low, high);
            if (middle == high) middle = low;
        }
        // Those equal to the middle one are where they belong.
        std::size_t behind = high + 1;
        while (behind > middle + 1 && order(behind - 1, middle) == 0) --behind;
        if (behind <= middle + 1)
            while (behind > begin && order(behind - 1, middle) == 0) --behind;
        if (behind > begin) parts.emplace_back(begin, behind);
        if (low < end) parts.emplace_back(low, end);
    }
}

}  // namespace cb::build::linking
