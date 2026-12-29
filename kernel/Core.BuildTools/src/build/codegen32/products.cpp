#include "build/codegen32/products.hpp"

#include <algorithm>
#include <bit>
#include <map>
#include <ranges>

namespace cb::build::codegen32 {

namespace {

using Kind = ProductStep::Kind;

constexpr int kMostSteps = 8;

struct Before {
    std::uint32_t times;   // the product before the step
    ProductStep step;
};

// Every step that can be the last one, the preferred ones first: this order, and the two exceptions after it, are what most of the products of
// Visual C++ 2.0 with 2 to 600 have where several are as short.
std::vector<Before> last_steps(std::uint32_t n) {
    std::vector<Before> all;
    const auto divided = [&](std::uint32_t by) {
        if (n % by == 0) all.push_back({n / by, {Kind::Times, static_cast<int>(by)}});
    };
    const auto added = [&](std::uint32_t by) {
        if (n % by == 1 && n > by) all.push_back({n / by, {Kind::Add, static_cast<int>(by)}});
    };
    const int zeros = std::countr_zero(n);
    const auto shifted = [&](int from, int to) {
        for (int k = std::min(from, zeros); k >= to; --k) all.push_back({n >> k, {Kind::Shift, k}});
    };
    shifted(31, 4);
    divided(9);
    shifted(3, 3);
    shifted(1, 1);
    divided(5);
    shifted(2, 2);
    if (n != 0xFFFFFFFF) all.push_back({n + 1, {Kind::LessOne}});
    added(8);
    divided(3);
    added(4);
    added(2);
    all.push_back({n - 1, {Kind::PlusOne}});
    std::erase_if(all, [](const Before& b) { return b.step.kind == Kind::Add && b.times == 1; });
    std::ranges::stable_partition(all, [](const Before& b) {
        const bool power = std::has_single_bit(b.times);
        return power && (b.step.kind == Kind::PlusOne || b.step.kind == Kind::LessOne || (b.step.kind == Kind::Times && b.step.count == 3 && b.times >= 16));
    });
    return all;
}

class Search {
public:
    // How many steps make the product, or one more than `most`.
    int steps(std::uint32_t n, int most) {
        if (n == 1) return 0;
        if (most <= 0) return most + 1;
        if (const auto known = known_.find(n); known != known_.end()) {
            if (known->second.exact) return std::min(known->second.steps, most + 1);
            if (known->second.steps > most) return most + 1;
        }
        int best = most + 1;
        for (const Before& b : last_steps(n)) best = std::min(best, steps(b.times, best - 2) + 1);
        known_.insert_or_assign(n, Known{best, best <= most});
        return best;
    }

private:
    struct Known {
        int steps;
        bool exact;   // otherwise: at least so many
    };
    std::map<std::uint32_t, Known> known_;
};

}  // namespace

std::vector<ProductStep> steps_of_product(std::uint32_t times) {
    if (times < 2) return {};
    Search search;
    int left = 0;
    for (int most = 1; most <= kMostSteps && left == 0; ++most)
        if (const int n = search.steps(times, most); n <= most) left = n;
    std::vector<ProductStep> all;
    for (std::uint32_t n = times; left > 0; --left) {
        const std::vector<Before> last = last_steps(n);
        const auto taken = std::ranges::find_if(last, [&](const Before& b) { return search.steps(b.times, left - 1) == left - 1; });
        all.push_back(taken->step);
        n = taken->times;
    }
    std::ranges::reverse(all);
    return all;
}

}  // namespace cb::build::codegen32
