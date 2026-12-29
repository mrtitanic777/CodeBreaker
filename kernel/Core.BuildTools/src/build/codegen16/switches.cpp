#include "build/codegen16/switches.hpp"

#include <algorithm>
#include <bit>
#include <map>
#include <optional>
#include <span>

namespace cb::build::codegen16 {

namespace {

// Neighbouring values that lead to one place.
struct Range {
    std::int32_t low, high;
    int label;
    bool single() const { return low == high; }
};
using Ranges = std::span<const Range>;

int count(Ranges cases) { return static_cast<int>(cases.size()); }

int values_of(Ranges cases) {
    int n = 0;
    for (const Range& r : cases) n += r.high - r.low + 1;
    return n;
}

std::uint32_t distance(std::int32_t from, std::int32_t to) { return static_cast<std::uint32_t>(to) - static_cast<std::uint32_t>(from); }

// The values that lie a step apart, beginning at the first.
struct Stride {
    std::uint32_t step = 0;         // 0: none was found
    std::uint32_t places = 0;       // from the first to the last of them
    std::int32_t offset = 0;        // what they are more than a multiple of the step
    std::vector<bool> fits;
    int fitting = 0;
};

class Planner {
public:
    Planner(int otherwise, bool with_sign, bool favour_size, int& labels) : otherwise_(otherwise), sign_(with_sign), size_(favour_size), labels_(labels) {}

    void search(Ranges cases, bool of_byte, bool outermost) {
        if (cases.empty()) return jump(otherwise_);
        const int n = count(cases), values = values_of(cases);
        const std::uint32_t span = distance(cases.front().low, cases.back().high) + 1;
        const int limit = most_in_chain(n, values) + (span == static_cast<std::uint32_t>(n) + 1 ? 1 : 0);
        if (n <= limit) {
            chain(cases, of_byte, outermost, true);
            return jump(otherwise_);
        }
        std::size_t split = 0;
        if (by_table(cases, values, span, of_byte, split)) return;
        if (split == 0) {
            if (size_) {
                chain(cases, of_byte, outermost, true);
                return jump(otherwise_);
            }
            if (!of_byte && last_goes_first(cases, 0x7F)) {
                last_first(cases);
                cases = cases.first(cases.size() - 1);
                of_byte = true;
            }
            split = place_to_split(cases, values);
        }
        const Range& at = cases[split - 1];
        const int right = labels_++;
        compare(at.high, of_byte);
        if (at.single()) {
            jump_if(Condition::Equal, at.label);
            jump_if(greater(), right);
        } else {
            jump_if(greater(), right);
            compare(at.low, of_byte);
            jump_if(sign_ ? Condition::GreaterEqual : Condition::AboveEqual, at.label);
        }
        search(cases.first(split - 1), of_byte, false);
        add(Search::Kind::Label).label = right;
        search(cases.subspan(split), of_byte, false);
    }

    std::vector<Search> done;

private:
    static int most_in_chain(int n, int values) { return values == n ? 5 : 3; }
    // how many places a table may have for each value
    std::uint32_t most_places(int n, int values) const { return values == n || size_ ? 3 : 4; }
    Condition greater() const { return sign_ ? Condition::Greater : Condition::Above; }

    Search& add(Search::Kind kind, std::int32_t number = 0, bool of_byte = false) {
        done.push_back({kind, number, of_byte, false, false, Condition::Equal, -1, {}});
        return done.back();
    }
    void compare(std::int32_t number, bool of_byte) { add(Search::Kind::Compare, number, of_byte); }
    void jump(int label) { add(Search::Kind::Jump).label = label; }
    void jump_if(Condition condition, int label) {
        Search& s = add(Search::Kind::JumpIf);
        s.condition = condition;
        s.label = label;
    }

    // The last value is asked for first, after which the others need only the low byte.
    static bool last_goes_first(Ranges cases, std::int32_t largest) {
        const Range &first = cases.front(), &last = cases.back();
        return cases.size() > 2 && first.low >= 0 && last.single() && last.low <= largest && last.low - first.low >= 2 * count(cases);
    }
    void last_first(Ranges cases) {
        compare(cases.back().low, false);
        jump_if(Condition::Equal, cases.back().label);
        jump_if(Condition::Above, otherwise_);
    }

    // One test after the other; what was taken off the value in the end. `takes`: the values are taken off, not compared with.
    // `last_may_lead`: the last value may be asked for first.
    std::int32_t chain(Ranges cases, bool of_byte, bool outermost, bool takes, bool last_may_lead = true) {
        // (a value further away than half of all numbers looks as if it were on the other side)
        if (sign_ && takes && distance(cases.front().low, cases.back().high) > 0x7FFF) takes = false;
        bool may_overflow = sign_ && takes && !of_byte && (outermost || cases.front().low < 0);
        if (last_may_lead && !of_byte && last_goes_first(cases, sign_ ? 0x7F : 0xFF)) {
            last_first(cases);
            cases = cases.first(cases.size() - 1);
            of_byte = true;
            may_overflow = false;
        }
        std::int32_t gone = 0;
        const auto test = [&](std::int32_t number, bool for_range) {
            if (!takes || number == gone) {
                compare(number - gone, of_byte);
                return;
            }
            add(Search::Kind::Take, number - gone, of_byte).for_range = for_range;
            gone = number;
        };
        for (const Range& r : cases) {
            test(r.low, !r.single());
            if (r.single()) {
                jump_if(Condition::Equal, r.label);
                continue;
            }
            jump_if(sign_ ? Condition::Less : Condition::Below, otherwise_);
            if (may_overflow) jump_if(Condition::Overflow, otherwise_);
            may_overflow = false;
            test(r.high, true);
            jump_if(sign_ ? Condition::LessEqual : Condition::BelowEqual, r.label);
        }
        return gone;
    }

    static Stride stride_of(Ranges cases) {
        Stride found;
        const std::int32_t first = cases[0].low, second = cases[1].low;
        std::uint32_t step = static_cast<std::uint32_t>(first < 0 ? -first : first);
        if (step < 2 || static_cast<std::uint32_t>(second) % step != 0) {
            step = distance(first, second);
            found.offset = static_cast<std::uint32_t>(first) % step == 0 ? 0 : first;
        }
        if (step < 2) return found;
        const auto place = [&](const Range& r) { return distance(found.offset, r.low) / step; };
        std::uint32_t last = place(cases[0]);
        found.fits.assign(cases.size(), false);
        int others = 0;
        for (std::size_t i = 0; i < cases.size(); ++i) {
            if (distance(found.offset, cases[i].low) % step != 0) {
                ++others;
                continue;
            }
            if (i + 1 == cases.size() && others > 1) return {};
            found.fits[i] = true;
            ++found.fitting;
            last = place(cases[i]);
        }
        found.step = step;
        found.places = last - place(cases[0]) + 1;
        return found;
    }

    // True when a table does it, after a few tests or none; else `split` may be where a stretch with a step ends.
    bool by_table(Ranges cases, int values, std::uint32_t span, bool of_byte, std::size_t& split) {
        const int n = count(cases);
        const Stride stride = stride_of(cases);
        if (span <= static_cast<std::uint32_t>(values) * most_places(n, values)) {
            const bool by_step = values == n && stride.fitting == n && (stride.step == 2 || (stride.step == 3 && size_));
            table(cases, by_step ? stride.step : 1, of_byte);
            return true;
        }
        if (values != n || stride.step == 0) return false;
        const int harder = std::has_single_bit(stride.step) || size_ ? 0 : 2;   // a division
        if (stride.fitting <= most_in_chain(n, values) + harder || stride.places > static_cast<std::uint32_t>(stride.fitting) * 3) return false;
        if (n - stride.fitting > most_in_chain(n, values)) {
            const std::size_t last = static_cast<std::size_t>(stride.fitting) - 1;
            if (distance(cases.front().low, cases[last].low) == (stride.places - 1) * stride.step) split = last + 1;
            return false;
        }
        std::vector<Range> in_table, beside;
        for (std::size_t i = 0; i < cases.size(); ++i) (stride.fits[i] ? in_table : beside).push_back(cases[i]);
        if (!beside.empty()) {
            // (the last one is asked for first only when no value of the table is negative: it sends all that is above it away, as numbers without a sign)
            const bool last_may_lead = stride.offset == 0 && beside.back().high > in_table.back().high && in_table.front().low >= 0;
            const std::int32_t gone = chain(beside, of_byte, false, stride.offset != 0, last_may_lead);
            for (Range& r : in_table) {
                r.low -= gone;
                r.high -= gone;
            }
        }
        table(in_table, stride.step, of_byte);
        return true;
    }

    void table(Ranges cases, std::uint32_t step, bool of_byte) {
        const std::int32_t first = cases.front().low, by = static_cast<std::int32_t>(step);
        std::int32_t last = cases.back().high - first;
        if (first != 0) add(Search::Kind::Take, first, of_byte);
        const bool shifts = step > 1 && std::has_single_bit(step);
        if (shifts) {
            add(Search::Kind::TestBits, by - 1);
            jump_if(Condition::NotEqual, otherwise_);
            if (step > 2) add(Search::Kind::ShiftRight, std::countr_zero(step) - 1);
        }
        compare(shifts ? last / (by / 2) : last, of_byte && step > 1 && !shifts);
        jump_if(Condition::Above, otherwise_);
        if (step > 1 && !shifts) {
            add(Search::Kind::DivideBy, by).of_byte = step <= 0xFF && last / by <= 0xFF;
            jump_if(Condition::NotEqual, otherwise_);
        }
        std::vector<int> targets(static_cast<std::size_t>(last / by) + 1, otherwise_);
        for (const Range& r : cases)
            for (std::int32_t v = r.low; v <= r.high; v += by) targets[static_cast<std::size_t>((v - first) / by)] = r.label;
        Search& s = add(Search::Kind::Table);
        s.scaled = shifts;
        s.targets = std::move(targets);
    }

    // The number of the case, from 1, whose value parts them: the one after a dense stretch, else the middle one.
    std::size_t place_to_split(Ranges cases, int values) const {
        const int n = count(cases);
        const std::size_t middle = static_cast<std::size_t>(n + 1) / 2;
        const std::uint32_t places = most_places(n, values);
        std::uint32_t before = 1;
        for (std::size_t i = 1; i < cases.size(); ++i, ++before) {
            const std::uint32_t gap = distance(cases[i - 1].low, cases[i].low);
            const bool alone = gap > places && i + 1 < cases.size() &&
                               static_cast<std::uint32_t>(cases[i].low) * 2 - static_cast<std::uint32_t>(cases[i - 1].low) <= static_cast<std::uint32_t>(cases[i + 1].low);
            if (alone || before * places < distance(cases.front().low, cases[i].low) + 1)
                return static_cast<int>(before) > most_in_chain(n, values) ? before + 1 : middle;
        }
        return middle;
    }

    const int otherwise_;
    const bool sign_, size_;
    int& labels_;
};

}  // namespace

std::vector<Search> plan_switch(const std::vector<Case>& cases, int otherwise, bool with_sign, bool favour_size, int& labels) {
    std::vector<Range> ranges;
    for (const Case& c : cases) {
        const std::int32_t v = with_sign ? static_cast<std::int32_t>(static_cast<std::int16_t>(c.value)) : static_cast<std::int32_t>(c.value & 0xFFFF);
        ranges.push_back({v, v, c.label});
    }
    std::ranges::sort(ranges, {}, &Range::low);
    std::vector<Range> joined;
    for (const Range& r : ranges) {
        if (!joined.empty() && joined.back().label == r.label && joined.back().high + 1 == r.low) joined.back().high = r.high;
        else joined.push_back(r);
    }
    Planner planner(otherwise, with_sign, favour_size, labels);
    planner.search(joined, false, true);
    return std::move(planner.done);
}

namespace {

bool goes_away(const Step& s) { return s.kind == Step::Kind::Jump || s.kind == Step::Kind::Return || s.kind == Step::Kind::Switch; }

// Where a label leads: past other labels and jumps onwards, to the first label of the place. (A jump back ends a loop: what leads to it leads to
// the loop's test, which is put there.)
std::vector<int> places_of_labels(const Function& f) {
    std::vector<int> first(static_cast<std::size_t>(f.labels), -1), next(static_cast<std::size_t>(f.labels), -1);
    for (std::size_t i = 0; i < f.body.size(); ++i) {
        if (f.body[i].kind != Step::Kind::Label) continue;
        const int name = f.body[i].label;
        std::size_t k = i;
        for (; k < f.body.size() && f.body[k].kind == Step::Kind::Label; ++k) first[static_cast<std::size_t>(f.body[k].label)] = name;
        if (k < f.body.size() && f.body[k].kind == Step::Kind::Jump) next[static_cast<std::size_t>(name)] = f.body[k].label;
        i = k - 1;
    }
    std::vector<std::size_t> place(first.size(), 0);
    for (std::size_t i = 0; i < f.body.size(); ++i)
        if (f.body[i].kind == Step::Kind::Label) place[static_cast<std::size_t>(f.body[i].label)] = i;
    for (std::size_t l = 0; l < next.size(); ++l)
        if (next[l] >= 0 && place[static_cast<std::size_t>(next[l])] < place[l]) next[l] = -1;
    std::vector<int> leads(first.size());
    for (std::size_t l = 0; l < leads.size(); ++l) {
        int to = first[l];
        for (int n = 0; n < f.labels && to >= 0 && next[static_cast<std::size_t>(to)] >= 0; ++n) to = first[static_cast<std::size_t>(next[static_cast<std::size_t>(to)])];
        leads[l] = to < 0 ? static_cast<int>(l) : to;
    }
    return leads;
}

// A case's code: the steps from its label to the next case's.
struct Piece {
    std::size_t from, to;
    std::int32_t rank;          // its lowest value; the default's is below all
    std::vector<std::size_t> after;   // the pieces that lead to it
};

std::vector<Piece> pieces_of(const Function& f, std::size_t at) {
    const std::vector<Step>& body = f.body;
    const Step& s = body[at];
    const bool with_sign = is_signed(s.value->type);
    std::map<int, std::int32_t> rank;   // of the labels
    constexpr std::int32_t kDefault = -0x10000;
    for (const Case& c : s.cases) {
        const std::int32_t v = with_sign ? static_cast<std::int32_t>(static_cast<std::int16_t>(c.value)) : static_cast<std::int32_t>(c.value & 0xFFFF);
        const auto [it, is_new] = rank.emplace(c.label, v);
        if (!is_new) it->second = std::min(it->second, v);
    }
    rank[s.label] = kDefault;
    std::vector<Piece> pieces;
    for (std::size_t i = at + 1; i < body.size(); ++i) {
        if (body[i].kind == Step::Kind::Label && (i == at + 1 || body[i - 1].kind != Step::Kind::Label)) {
            std::optional<std::int32_t> first;
            for (std::size_t k = i; k < body.size() && body[k].kind == Step::Kind::Label; ++k)
                if (const auto it = rank.find(body[k].label); it != rank.end()) first = first ? std::min(*first, it->second) : it->second;
            if (first) {
                if (!pieces.empty()) pieces.back().to = i;
                pieces.push_back({i, i, *first, {}});
            }
        }
        if (pieces.empty()) break;
    }
    return pieces;
}

// The cases' code in the order of their values, the default's first; what another case goes on into comes after all that only the switch leads to.
void order_cases(Function& f, std::size_t at) {
    std::vector<Step>& body = f.body;
    std::vector<Piece> pieces = pieces_of(f, at);
    if (pieces.empty()) return;
    std::vector<std::size_t> place(static_cast<std::size_t>(f.labels), 0);
    for (std::size_t i = 0; i < body.size(); ++i)
        if (body[i].kind == Step::Kind::Label) place[static_cast<std::size_t>(body[i].label)] = i;
    // where the pieces before the last one go on after the switch
    std::size_t next = body.size();
    const std::size_t last = pieces.back().from;
    for (std::size_t i = at + 1; i < last; ++i)
        if (body[i].kind == Step::Kind::Jump)
            if (const std::size_t to = place[static_cast<std::size_t>(body[i].label)]; to >= last) next = std::min(next, to);
    const auto only_labels = [&](std::size_t from, std::size_t to) {
        return std::all_of(body.begin() + static_cast<std::ptrdiff_t>(from), body.begin() + static_cast<std::ptrdiff_t>(to), [](const Step& k) { return k.kind == Step::Kind::Label; });
    };
    if (next < body.size() && only_labels(last, next)) {
        next = last;   // (no case, or one that does nothing)
        pieces.pop_back();
        if (pieces.empty()) return;
    } else {
        // the last piece ends there, or before it with a jump away that nothing in the piece leads past
        std::size_t reached = last;
        for (std::size_t end = last; end < next; ++end) {
            if (body[end].kind == Step::Kind::Branch) reached = std::max(reached, place[static_cast<std::size_t>(body[end].label)]);
            if (goes_away(body[end]) && reached <= end) {
                next = end + 1;
                break;
            }
        }
        if (next == body.size() && !goes_away(body.back())) return;
        pieces.back().to = next;
    }
    const auto piece_at = [&](std::size_t step) {
        std::size_t n = 0;
        while (n < pieces.size() && !(step >= pieces[n].from && step < pieces[n].to)) ++n;
        return n;
    };
    const auto leads = [&](std::size_t from, std::size_t to) {
        if (from != to && to < pieces.size() && std::ranges::count(pieces[to].after, from) == 0) pieces[to].after.push_back(from);
    };
    for (std::size_t n = 0; n < pieces.size(); ++n) {
        for (std::size_t i = pieces[n].from; i < pieces[n].to; ++i) {
            if (body[i].kind != Step::Kind::Jump && body[i].kind != Step::Kind::Branch) continue;
            const std::size_t to = place[static_cast<std::size_t>(body[i].label)];
            if (to > at && to < pieces[n].from) return;   // (a loop with cases in it)
            leads(n, piece_at(to));
        }
        if (!goes_away(body[pieces[n].to - 1])) leads(n, n + 1);
    }
    std::vector<std::size_t> order;
    std::vector<bool> placed(pieces.size(), false), outside(pieces.size(), false);
    // (in a loop: one that leaves the function comes after the loop)
    std::size_t loop_end = 0;
    for (std::size_t i = at + 1; i < body.size(); ++i)
        if ((body[i].kind == Step::Kind::Jump || body[i].kind == Step::Kind::Branch) && place[static_cast<std::size_t>(body[i].label)] < at) loop_end = i + 1;
    if (loop_end < body.size() && loop_end >= next && body[loop_end - 1].kind == Step::Kind::Jump)
        for (std::size_t n = 0; n < pieces.size(); ++n) {
            const auto code = std::span(body).subspan(pieces[n].from, pieces[n].to - pieces[n].from);
            const bool goes_on = std::ranges::any_of(code, [](const Step& k) { return k.kind == Step::Kind::Jump || k.kind == Step::Kind::Branch || k.kind == Step::Kind::Switch; });
            outside[n] = placed[n] = code.back().kind == Step::Kind::Return && !goes_on && pieces[n].after.empty();
        }
    const std::size_t left_out = static_cast<std::size_t>(std::ranges::count(outside, true));
    const auto take = [&](bool first_ones) {
        std::size_t best = pieces.size();
        for (std::size_t n = 0; n < pieces.size(); ++n)
            if (!placed[n] && (first_ones ? pieces[n].after.empty() : std::ranges::all_of(pieces[n].after, [&](std::size_t k) { return placed[k]; })) &&
                (best == pieces.size() || pieces[n].rank < pieces[best].rank)) best = n;
        if (best == pieces.size()) return false;
        placed[best] = true;
        order.push_back(best);
        return true;
    };
    while (take(true)) {}
    while (take(false)) {}
    if (order.size() + left_out != pieces.size() || (left_out == 0 && std::ranges::is_sorted(order))) return;
    std::vector<Step> later;
    for (std::size_t n = 0; n < pieces.size(); ++n)
        if (outside[n]) later.insert(later.end(), body.begin() + static_cast<std::ptrdiff_t>(pieces[n].from), body.begin() + static_cast<std::ptrdiff_t>(pieces[n].to));
    body.insert(body.begin() + static_cast<std::ptrdiff_t>(loop_end), later.begin(), later.end());
    std::vector<Step> ordered;
    for (std::size_t k = 0; k < order.size(); ++k) {
        const Piece& p = pieces[order[k]];
        ordered.insert(ordered.end(), body.begin() + static_cast<std::ptrdiff_t>(p.from), body.begin() + static_cast<std::ptrdiff_t>(p.to));
        if (goes_away(ordered.back()) || (k + 1 < order.size() ? order[k + 1] == order[k] + 1 : p.to == next)) continue;
        Step on;   // (it went on with what stood there)
        on.kind = Step::Kind::Jump;
        on.label = body[p.to].label;
        ordered.push_back(on);
    }
    body.erase(body.begin() + static_cast<std::ptrdiff_t>(at) + 1, body.begin() + static_cast<std::ptrdiff_t>(next));
    body.insert(body.begin() + static_cast<std::ptrdiff_t>(at) + 1, ordered.begin(), ordered.end());
}

}  // namespace

void settle_switches(Function& f) {
    if (std::ranges::none_of(f.body, [](const Step& s) { return s.kind == Step::Kind::Switch; })) return;
    const std::vector<int> leads = places_of_labels(f);
    for (std::size_t i = 0; i < f.body.size(); ++i) {
        Step& s = f.body[i];
        if (s.kind != Step::Kind::Switch) continue;
        s.label = leads[static_cast<std::size_t>(s.label)];
        for (Case& c : s.cases) c.label = leads[static_cast<std::size_t>(c.label)];
        std::erase_if(s.cases, [&](const Case& c) { return c.label == s.label; });
    }
    for (std::size_t i = 0; i < f.body.size(); ++i)
        if (f.body[i].kind == Step::Kind::Switch) order_cases(f, i);
}

}  // namespace cb::build::codegen16
