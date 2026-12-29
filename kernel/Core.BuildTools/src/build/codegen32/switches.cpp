#include "build/codegen32/switches.hpp"

#include <algorithm>
#include <span>

#include "build/codegen16/switches.hpp"

namespace cb::build::codegen32 {

namespace {

// Neighbouring values that lead to one place.
struct Range {
    std::int64_t low, high;
    int label;
    bool single() const { return low == high; }
};
using Ranges = std::span<const Range>;

class Planner {
public:
    Planner(int otherwise, bool with_sign, bool favour_size, int& labels) : otherwise_(otherwise), sign_(with_sign), size_(favour_size), labels_(labels) {}

    void search(Ranges cases) {
        int tests = 0;
        for (const Range& r : cases) tests += r.single() ? 1 : 2;
        if (tests <= (size_ ? 7 : 3)) {
            for (const Range& r : cases) test(r);
            return jump(otherwise_);
        }
        const std::int64_t span = cases.back().high - cases.front().low;
        if (span <= kPlaces * static_cast<std::int64_t>(cases.size()) || (!size_ && span < 255)) return table(cases);
        const std::size_t at = place_to_split(cases);
        const Range& r = cases[at];
        const int right = labels_++;
        compare(r.high);
        jump_if(Relation::Greater, right);
        if (!r.single()) compare(r.low);
        jump_if(r.single() ? Relation::Equal : Relation::GreaterEqual, r.label);
        search(cases.first(at));
        add(Search::Kind::Label).label = right;
        search(cases.subspan(at + 1));
    }

    std::vector<Search> done;

private:
    // how many places a table may have for each range
    static constexpr std::int64_t kPlaces = 4;

    Search& add(Search::Kind kind, std::int64_t value = 0) {
        done.emplace_back();
        done.back().kind = kind;
        done.back().number = static_cast<std::int32_t>(value);
        return done.back();
    }
    void compare(std::int64_t value) { add(Search::Kind::Compare, value); }
    void jump(int label) { add(Search::Kind::Jump).label = label; }
    void jump_if(Relation r, int label) {
        Search& s = add(Search::Kind::JumpIf);
        s.condition = codegen32::condition_of(r, sign_);
        s.label = label;
    }

    void test(const Range& r) {
        compare(r.low);
        if (r.single()) return jump_if(Relation::Equal, r.label);
        jump_if(Relation::Less, otherwise_);
        compare(r.high);
        jump_if(Relation::LessEqual, r.label);
    }

    void table(Ranges cases) {
        const std::int64_t first = cases.front().low;
        Search& s = add(Search::Kind::Table, first);
        s.label = otherwise_;
        const auto places = static_cast<std::size_t>(cases.back().high - first) + 1;
        // a byte for each place and an address for each range, when that is shorter
        if (places * 4 >= places + 4 * (cases.size() + 1) + 4 && cases.size() < 256) {
            s.places.assign(places, static_cast<std::uint8_t>(cases.size()));
            for (std::size_t i = 0; i < cases.size(); ++i) {
                s.targets.push_back(cases[i].label);
                for (std::int64_t v = cases[i].low; v <= cases[i].high; ++v) s.places[static_cast<std::size_t>(v - first)] = static_cast<std::uint8_t>(i);
            }
            s.targets.push_back(otherwise_);
            return;
        }
        s.targets.assign(places, otherwise_);
        for (const Range& r : cases)
            for (std::int64_t v = r.low; v <= r.high; ++v) s.targets[static_cast<std::size_t>(v - first)] = r.label;
    }

    // The one after a dense stretch, or the second when the first is far from it.
    static std::size_t place_to_split(Ranges cases) {
        for (std::size_t i = 1; i < cases.size(); ++i) {
            const std::int64_t gap = cases[i].low - cases[i - 1].high;
            const bool alone = gap > kPlaces && i + 1 < cases.size() && gap <= cases[i + 1].low - cases[i].high;
            if (alone || static_cast<std::int64_t>(i) * kPlaces < cases[i].high - cases.front().low + 1) return i;
        }
        return cases.size() / 2;
    }

    const int otherwise_;
    const bool sign_, size_;
    int& labels_;
};

}  // namespace

std::vector<Search> plan_switch(const std::vector<codegen16::Case>& cases, int otherwise, bool with_sign, bool favour_size, int& labels) {
    std::vector<Range> ranges;
    for (const codegen16::Case& c : cases) {
        const std::int64_t v = with_sign ? static_cast<std::int64_t>(static_cast<std::int32_t>(c.value)) : static_cast<std::int64_t>(c.value);
        ranges.push_back({v, v, c.label});
    }
    std::ranges::sort(ranges, {}, &Range::low);
    std::vector<Range> joined;
    for (const Range& r : ranges) {
        if (!joined.empty() && joined.back().label == r.label && joined.back().high + 1 == r.low) joined.back().high = r.high;
        else joined.push_back(r);
    }
    Planner planner(otherwise, with_sign, favour_size, labels);
    planner.search(joined);
    return std::move(planner.done);
}

void settle_switches(Function& f) {
    int end = -1;      // (a switch without a default goes on behind the function's code)
    for (codegen16::Step& s : f.body) {
        if (s.kind != codegen16::Step::Kind::Switch || s.label >= 0) continue;
        if (end < 0) end = f.labels++;
        s.label = end;
    }
    if (end >= 0) {
        f.body.emplace_back();
        f.body.back().kind = codegen16::Step::Kind::Label;
        f.body.back().label = end;
    }
    codegen16::settle_switches(f);
}

}  // namespace cb::build::codegen32
