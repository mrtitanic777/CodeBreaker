#include "build/codegen16/rebuilt_switches.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {

namespace {

bool goes_away(const Step& s) { return s.kind == Step::Kind::Jump || s.kind == Step::Kind::Return || s.kind == Step::Kind::Switch; }

// Working it out twice gives the same, and changes nothing.
bool is_steady(const Node& e) {
    if (e.is_volatile || e.op == Op::Assign || e.op == Op::Update || e.op == Op::Call || e.op == Op::Copy) return false;
    for (const Node* k : {e.a, e.b, e.c})
        if (k && !is_steady(*k)) return false;
    return true;
}

// `subject` is one of `values`, or is none of them.
struct Test {
    Node* subject = nullptr;
    std::vector<std::uint32_t> values;
    bool is_one = true;
};

std::optional<Test> test_of(Node& e) {
    if (e.op == Op::OrOr || e.op == Op::AndAnd) {   // a == 1 || a == 2; a != 1 && a != 2
        std::optional<Test> first = test_of(*e.a), second = test_of(*e.b);
        const bool wanted = e.op == Op::OrOr;
        if (!first || !second || first->is_one != wanted || second->is_one != wanted || !same_tree(*first->subject, *second->subject)) return std::nullopt;
        first->values.insert(first->values.end(), second->values.begin(), second->values.end());
        return first;
    }
    const auto fits = [](const Node& x) { return (size_of(x.type) == 1 || size_of(x.type) == 2) && x.op != Op::Constant && is_steady(x); };
    if (e.op == Op::Not) {
        std::optional<Test> t = test_of(*e.a);
        if (t) t->is_one = !t->is_one;
        return t;
    }
    if (e.op == Op::Load && fits(e)) return Test{&e, {0}, false};   // (x: x != 0)
    if (e.op != Op::Compare || (e.relation != Relation::Equal && e.relation != Relation::NotEqual) || e.b->op != Op::Constant || !fits(*e.a)) return std::nullopt;
    const std::uint32_t mask = size_of(e.a->type) == 1 ? 0xFF : 0xFFFF;
    return Test{e.a, {static_cast<std::uint32_t>(e.b->value) & mask}, e.relation == Relation::Equal};
}
// With `is_one`: the branch is taken for those values; without: for all others.
std::optional<Test> test_of(const Step& s) {
    if (s.kind != Step::Kind::Branch) return std::nullopt;
    std::optional<Test> t = test_of(*s.value);
    if (t && !s.when) t->is_one = !t->is_one;
    return t;
}

class Finder {
public:
    explicit Finder(Function& f) : f_(f) {}

    void run() {
        f_.chains_found = 0;
        for (std::size_t s = 0; s < f_.body.size(); ++s) {
            std::optional<Chain> chain = chain_at(s);
            if (!chain) continue;
            const bool wanted = (f_.chains >> std::min(f_.chains_found++, 31) & 1) != 0;
            if (!wanted) {
                refused_.insert(refused_.end(), chain->tests.begin(), chain->tests.end());
                continue;
            }
            const auto at = f_.body.begin() + static_cast<std::ptrdiff_t>(s);
            std::vector<Step> instead = made_of(*chain);
            f_.body.erase(at, f_.body.begin() + static_cast<std::ptrdiff_t>(chain->end));
            f_.body.insert(f_.body.begin() + static_cast<std::ptrdiff_t>(s), std::make_move_iterator(instead.begin()), std::make_move_iterator(instead.end()));
        }
    }

private:
    // One way out of the chain: to a label, or into the steps that stand behind the test.
    struct Way {
        std::vector<std::uint32_t> values;
        int label = -1;
        std::size_t from = 0, to = 0;
        int goes_on = -1;   // these steps go on at this label
    };
    struct Chain {
        Node* subject = nullptr;
        std::vector<Way> ways;
        std::size_t end = 0;         // where the function goes on for the other values
        std::vector<const Node*> tests;
    };

    std::ptrdiff_t ways_to(int label) const {
        std::ptrdiff_t ways = 0;
        for (const Step& s : f_.body) {
            if ((s.kind == Step::Kind::Jump || s.kind == Step::Kind::Branch || s.kind == Step::Kind::Switch) && s.label == label) ++ways;
            ways += std::ranges::count_if(s.cases, [&](const Case& c) { return c.label == label; });
        }
        return ways;
    }

    std::optional<Chain> chain_at(std::size_t s) const {
        Chain c;
        std::vector<std::uint32_t> known;
        std::size_t at = s;
        while (at < f_.body.size()) {
            const Step& step = f_.body[at];
            std::optional<Test> t = test_of(step);
            if (std::ranges::find(refused_, step.value) != refused_.end()) break;   // (what is left of a chain is none of its own)
            if (!t || (c.subject && !same_tree(*c.subject, *t->subject))) break;
            Way way;
            std::size_t next = at + 1;
            bool is_last = false;
            if (t->is_one) {
                way.label = step.label;
            } else {
                // the steps up to the branch's label are done for these values alone
                const auto label = std::find_if(f_.body.begin() + static_cast<std::ptrdiff_t>(next), f_.body.end(),
                                                [&](const Step& k) { return k.kind == Step::Kind::Label && k.label == step.label; });
                if (label == f_.body.end()) break;
                way.from = next;
                way.to = static_cast<std::size_t>(label - f_.body.begin());
                if (way.to == way.from) break;
                if (!goes_away(f_.body[way.to - 1])) {
                    way.goes_on = step.label;
                    is_last = true;
                }
                is_last = is_last || ways_to(step.label) != 1;   // (it is come to from elsewhere too)
                next = way.to + (is_last ? 0 : 1);
            }
            for (const std::uint32_t v : t->values)
                if (std::ranges::find(known, v) == known.end()) {
                    known.push_back(v);
                    way.values.push_back(v);
                }
            c.subject = c.subject ? c.subject : t->subject;
            c.ways.push_back(std::move(way));
            c.tests.push_back(step.value);
            c.end = at = next;
            if (is_last) break;
        }
        if (known.size() < 2 || (c.ways.size() < 2 && known.size() < 3)) return std::nullopt;
        return c;
    }

    // From the first value to the last: as numbers with a sign they may lie closer together.
    static bool is_closer_with_sign(const std::vector<Case>& cases) {
        const auto width = [&](auto as) {
            const auto [low, high] = std::ranges::minmax(cases, {}, [&](const Case& c) { return as(c.value); });
            return as(high.value) - as(low.value);
        };
        return width([](std::uint32_t v) { return static_cast<std::int32_t>(static_cast<std::int16_t>(v)); }) < width([](std::uint32_t v) { return static_cast<std::int32_t>(v); });
    }

    static Step step_of(Step::Kind kind, int label) {
        Step s;
        s.kind = kind;
        s.label = label;
        return s;
    }

    std::vector<Step> made_of(const Chain& c) {
        std::vector<Step> out(1);
        std::vector<Case> cases;
        for (const Way& w : c.ways) {
            int label = w.label;
            if (label < 0) {
                label = f_.labels++;
                out.push_back(step_of(Step::Kind::Label, label));
                out.insert(out.end(), f_.body.begin() + static_cast<std::ptrdiff_t>(w.from), f_.body.begin() + static_cast<std::ptrdiff_t>(w.to));
                if (w.goes_on >= 0) out.push_back(step_of(Step::Kind::Jump, w.goes_on));
            }
            for (const std::uint32_t v : w.values) cases.push_back({v, label});
        }
        Step& chosen = out.front();
        chosen.kind = Step::Kind::Switch;
        const bool of_byte = size_of(c.subject->type) == 1;
        chosen.value = f_.make(Op::Cast, of_byte ? Type::U8 : is_closer_with_sign(cases) ? Type::I16 : Type::U16);
        chosen.value->a = c.subject;
        chosen.cases = std::move(cases);
        chosen.label = f_.labels++;
        const int rest = chosen.label;
        out.push_back(step_of(Step::Kind::Label, rest));
        return out;
    }

    Function& f_;
    std::vector<const Node*> refused_;   // the tests of the chains that stay as they are
};

}  // namespace

void find_rebuilt_switches(Function& f) { Finder(f).run(); }

}  // namespace cb::build::codegen16
