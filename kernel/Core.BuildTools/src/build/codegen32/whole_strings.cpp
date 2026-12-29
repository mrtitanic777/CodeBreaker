#include "build/codegen32/whole_strings.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "build/codegen32/whole_trees.hpp"

namespace cb::build::codegen32::whole {

namespace {

using Kind = Step::Kind;
using Steps = std::map<int, std::uint32_t>;      // what is added to each variable

bool holds(std::int64_t a, Relation r, std::int64_t b) {
    switch (r) {
    case Relation::Equal: return a == b;
    case Relation::NotEqual: return a != b;
    case Relation::Less: return a < b;
    case Relation::LessEqual: return a <= b;
    case Relation::Greater: return a > b;
    case Relation::GreaterEqual: return a >= b;
    }
    return false;
}

class Finder {
public:
    explicit Finder(Function& f) : f_(f), simple_(f) {}

    // Replaces the first loop that can be; false: there is none.
    bool one() {
        for (std::size_t at = 0; at + 1 < f_.body.size(); ++at)
            if (f_.body[at].kind == Kind::Label && loop(at)) return true;
        return false;
    }
    bool finds() {
        only_asks_ = true;
        return one();
    }

private:
    struct Test {
        Relation stays = Relation::NotEqual;     // the loop goes on while `side` is so to `limit`
        bool with_sign = false;
        int counter = -1;
        std::uint32_t plus = 0;                  // side: the counter as the pass begins, plus this
        const Node* limit = nullptr;             // none: 0
    };
    struct Store {
        Sum to, from;
        const Node* value = nullptr;             // none: it copies
        int size = 0;
        bool downwards = false;
    };

    bool loop(std::size_t top) {
        std::size_t end = top + 1;
        while (end < f_.body.size() && (f_.body[end].kind == Kind::Evaluate || f_.body[end].kind == Kind::Label || (end == top + 1 && f_.body[end].kind == Kind::Branch))) ++end;
        if (end >= f_.body.size() || f_.body[end].label != f_.body[top].label || uses_of(f_, f_.body[top].label) != 1) return false;
        const bool asks_first = f_.body[top + 1].kind == Kind::Branch;
        if (f_.body[end].kind != (asks_first ? Kind::Jump : Kind::Branch)) return false;

        steps_.clear();
        stores_.clear();
        globals_.clear();
        if (!only_numbers_change(top, end)) return false;
        Test test;
        Steps after_test;
        if (asks_first) {
            if (!read_test(f_.body[top + 1], false, test)) return false;
            for (const auto& [local, by] : steps_)
                if (by != 0) after_test[local] = by;
        }
        for (std::size_t at = asks_first ? top + 2 : top + 1; at < end; ++at) {
            if (f_.body[at].kind == Kind::Label) {
                if (uses_of(f_, f_.body[at].label) != 0) return false;
                continue;
            }
            if (!statement(*f_.body[at].value)) return false;
        }
        if (!asks_first && !read_test(f_.body[end], true, test)) return false;
        if (stores_.empty() || !apart()) return false;
        for (Store& s : stores_)
            if (!goes_along(s)) return false;
        if (!f_.shortest && !after_test.empty()) return false;      // (Visual C++ leaves it: a loop is as fast)

        const Known known(f_, simple_, top);
        const auto by = static_cast<std::int32_t>(steps_[test.counter]);
        std::optional<std::uint32_t> passes;
        if (const auto from = known.value_of(test.counter), limit = test.limit == nullptr ? std::optional<std::int64_t>(0) : known.value_of(*test.limit); from && limit) {
            passes = count(static_cast<std::uint32_t>(*from) + test.plus, static_cast<std::uint32_t>(*limit), by, test, !asks_first);
            if (!passes || *passes == 0) return false;
        } else if (const auto places = both_in_one(top, test)) {
            Test between = test;
            between.with_sign = true;      // (from where the object begins)
            passes = count(places->first + test.plus, places->second, by, between, !asks_first);
            if (!passes || *passes == 0) return false;
        } else if (!asks_first || !can_be_counted(test, by, known)) return false;
        if (only_asks_) return true;
        replace(top, end, asks_first, test, after_test, passes, known);
        return true;
    }

    // Whether variables that are only read and written whole change by numbers alone, and by nothing else.
    bool only_numbers_change(std::size_t top, std::size_t end) {
        changed_.clear();
        for (std::size_t at = top + 1; at <= end; ++at)
            if (f_.body[at].value != nullptr && !changes(*f_.body[at].value)) return false;
        return true;
    }
    bool changes(const Node& n) {
        if (n.op == Op::Assign || n.op == Op::Update)
            if (const int local = simple_.of(n); local >= 0) {
                if (!change_of(n, simple_)) return false;
                changed_.insert(local);
            }
        bool good = true;
        each_below(n, [&](const Node& x) { good = good && changes(x); });
        return good;
    }

    // --- one pass through the loop ---
    // The value as a sum of what the variables hold as the pass begins.
    bool add_up(const Node& n, std::uint32_t times, Sum& sum) {
        if (!is_word(n.type)) return false;
        const auto number_of = [](const Node* x) { return x->op == Op::Constant && is_small(x->type) ? std::optional(static_cast<std::uint32_t>(as(x->type, x->value))) : std::nullopt; };
        switch (n.op) {
        case Op::Constant: sum.number += times * static_cast<std::uint32_t>(n.value); return true;
        case Op::GlobalAddress: case Op::LocalAddress:
            if (sum.name != nullptr || times != 1) return false;
            sum.name = &n;
            sum.number += static_cast<std::uint32_t>(n.value);
            return true;
        case Op::Load: case Op::Update: {
            const int local = simple_.of(n);
            if (local < 0) return false;
            std::uint32_t so_far = steps_[local];
            if (n.op == Op::Update) {
                steps_[local] += change_of(n, simple_)->by;
                if (!n.old_value) so_far = steps_[local];
            }
            sum.number += times * so_far;
            if ((sum.variables[local] += times) == 0) sum.variables.erase(local);
            return true;
        }
        case Op::Cast: return add_up(*n.a, times, sum);
        case Op::Add: return add_up(*n.a, times, sum) && add_up(*n.b, times, sum);
        case Op::Sub: return add_up(*n.a, times, sum) && add_up(*n.b, 0u - times, sum);
        case Op::Mul:
            if (const auto by = number_of(n.b)) return add_up(*n.a, times * *by, sum);
            if (const auto by = number_of(n.a)) return add_up(*n.b, times * *by, sum);
            return false;
        case Op::Shl:
            if (const auto by = number_of(n.b); by && *by < 32) return add_up(*n.a, times << *by, sum);
            return false;
        default: return false;
        }
    }
    // Whether it is the same in every pass. What it reads of variables with names is left in globals_: nothing may be stored there.
    bool is_fixed(const Node& n) {
        switch (n.op) {
        case Op::Constant: case Op::Number: case Op::GlobalAddress: case Op::LocalAddress: return true;
        case Op::Load:
            if (n.is_volatile || n.type == Type::Record) return false;
            if (n.a->op == Op::GlobalAddress) {
                globals_.insert(n.a->symbol);
                return true;
            }
            return simple_.of(n) >= 0 && !changed_.contains(simple_.of(n));
        case Op::Cast: case Op::Negate: case Op::Complement: return !is_float(n.type) && !is_float(n.a->type) && is_fixed(*n.a);
        case Op::Add: case Op::Sub: case Op::And: case Op::Or: case Op::Xor: return is_small(n.type) && is_fixed(*n.a) && is_fixed(*n.b);
        default: return false;
        }
    }
    bool read_test(const Step& s, bool stays_when_taken, Test& test) {
        const Node* n = s.value;
        bool truth = s.when == stays_when_taken;
        for (;;) {
            if (n->op == Op::Not) truth = !truth;
            else if (n->op == Op::Compare && n->b->op == Op::Constant && n->b->value == 0 && (n->a->op == Op::Compare || n->a->op == Op::Not) && (n->relation == Relation::Equal || n->relation == Relation::NotEqual)) {
                if (n->relation == Relation::Equal) truth = !truth;
            } else if (!(n->op == Op::Cast && is_word(n->type) && (is_word(n->a->type) || n->a->op == Op::Compare || n->a->op == Op::Not))) break;
            n = n->a;
        }
        const Node* side = n;
        if (n->op == Op::Compare) {
            if (!is_word(n->a->type)) return false;
            test.stays = truth ? n->relation : codegen16::opposite(n->relation);
            test.with_sign = is_signed(n->a->type);
            side = n->a;
            test.limit = n->b;
            if (is_fixed(*side)) {
                std::swap(side, test.limit);
                test.stays = codegen16::swapped(test.stays);
            }
            if (!is_fixed(*test.limit)) return false;
        } else {
            if (!truth || !is_word(n->type)) return false;
            test.stays = Relation::NotEqual;
        }
        Sum sum;
        if (test.stays == Relation::Equal || !add_up(*side, 1, sum) || sum.name != nullptr || sum.variables.size() != 1 || sum.variables.begin()->second != 1) return false;
        test.counter = sum.variables.begin()->first;
        test.plus = sum.number;
        return changed_.contains(test.counter);
    }
    bool statement(const Node& n) {
        if (const auto change = change_of(n, simple_)) {
            steps_[change->local] += change->by;
            return true;
        }
        if (n.op != Op::Assign || n.is_volatile || simple_.of(n) >= 0) return false;
        Store s;
        s.size = n.type == Type::Record ? n.size : size_of(n.type);
        if (s.size == 0 || !add_up(*n.a, 1, s.to)) return false;
        if (n.type != Type::Record && is_fixed(*n.b) && (!is_float(n.type) || pattern_of(*n.b))) s.value = n.b;
        else {
            const Node* from = n.b;
            while (from->op == Op::Cast && is_small(from->type) && is_small(from->a->type) && size_of(from->type) >= s.size && size_of(from->a->type) >= s.size) from = from->a;
            const int size = from->type == Type::Record ? from->size : size_of(from->type);
            if (from->op != Op::Load || from->is_volatile || simple_.of(*from) >= 0 || size != s.size || is_float(from->type) != is_float(n.type) || !add_up(*from->a, 1, s.from)) return false;
        }
        stores_.push_back(std::move(s));
        return true;
    }
    // Four bytes that a number of the coprocessor's consists of, once or twice over.
    static std::optional<std::uint32_t> pattern_of(const Node& n) {
        if (n.op != Op::Number) return std::nullopt;
        if (n.type == Type::F32) return std::bit_cast<std::uint32_t>(static_cast<float>(n.number));
        const auto bits = std::bit_cast<std::uint64_t>(n.number);
        return bits >> 32 == (bits & 0xFFFFFFFF) ? std::optional(static_cast<std::uint32_t>(bits)) : std::nullopt;
    }

    // --- all of them ---
    std::uint32_t moves_by(const Sum& sum) {
        std::uint32_t by = 0;
        for (const auto& [local, times] : sum.variables) by += times * steps_[local];
        return by;
    }
    // Whether each place follows on the one before it.
    bool goes_along(Store& s) {
        const std::uint32_t by = moves_by(s.to), size = static_cast<std::uint32_t>(s.size);
        s.downwards = by == 0u - size;
        if (by != size && !s.downwards) return false;
        if (s.value != nullptr) return true;
        if (moves_by(s.from) != by) return false;
        if (are_two(s.to, s.from)) return true;
        // by pointers: the same bytes in the same order, or it stays
        if (!f_.shortest || (s.size != 1 && s.size != 2 && (s.size % 4 != 0 || (s.downwards && s.size != 4)))) return false;
        const auto ahead = static_cast<std::int32_t>(s.to.number - s.from.number);
        return !s.to.has_name_of(s.from) || (s.to.variables == s.from.variables ? (s.downwards ? ahead >= 0 : ahead <= 0) : s.to.name == nullptr);
    }
    static bool are_two(const Sum& a, const Sum& b) { return a.name != nullptr && b.name != nullptr && !a.has_name_of(b); }
    // Whether no statement sees what another one, or it itself, has stored.
    bool apart() const {
        if (!globals_.empty() && (f_.shortest || std::ranges::any_of(stores_, [&](const Store& s) { return s.to.name == nullptr || (s.to.name->op == Op::GlobalAddress && globals_.contains(s.to.name->symbol)); })))
            return false;      // (in a rebuilt module two names may be parts of one object)
        if (stores_.size() == 1) return true;
        if (f_.shortest) return false;
        for (const Store& s : stores_)
            for (const Store& other : stores_)
                if (&s != &other && (!are_two(s.to, other.to) || (other.value == nullptr && !are_two(s.to, other.from)))) return false;
        return true;
    }

    // --- how often ---
    // for (p = a; p < a + 10; p++): where the counter begins in the object, and where its end is.
    std::optional<std::pair<std::uint32_t, std::uint32_t>> both_in_one(std::size_t top, const Test& test) {
        Sum first, limit;
        if (test.limit == nullptr || !add_up(*test.limit, 1, limit) || limit.name == nullptr || !limit.variables.empty()) return std::nullopt;
        for (std::size_t at = top; at > 0 && f_.body[at - 1].kind == Kind::Evaluate; --at) {
            const Node& n = *f_.body[at - 1].value;
            if (simple_.of(n) == test.counter && n.op == Op::Assign) {
                const bool is = add_up(*n.b, 1, first) && first.variables.empty() && first.name != nullptr && first.has_name_of(limit);
                return is ? std::optional(std::pair(first.number, limit.number)) : std::nullopt;
            }
            if (is_changed_in(n, test.counter)) return std::nullopt;
        }
        return std::nullopt;
    }
    bool is_changed_in(const Node& n, int local) const {
        bool is = (n.op == Op::Assign || n.op == Op::Update) && simple_.of(n) == local;
        each_below(n, [&](const Node& x) { is = is || is_changed_in(x, local); });
        return is;
    }
    // The counter is `from` when it is first asked. `at_least_once`: ... after the first pass.
    static std::optional<std::uint32_t> count(std::uint32_t from, std::uint32_t limit, std::int32_t by, const Test& test, bool at_least_once) {
        if (by == 0) return std::nullopt;
        const auto wide = [&](std::uint32_t v) { return test.with_sign ? std::int64_t{static_cast<std::int32_t>(v)} : std::int64_t{v}; };
        const std::int64_t x = wide(from), to = wide(limit), more = at_least_once ? 1 : 0;
        if (!holds(x, test.stays, to)) return static_cast<std::uint32_t>(more);
        const bool is_strict = test.stays != Relation::LessEqual && test.stays != Relation::GreaterEqual;
        const bool rises = test.stays == Relation::Less || test.stays == Relation::LessEqual || (test.stays == Relation::NotEqual && x < to);
        if (rises != (by > 0)) return std::nullopt;
        const std::int64_t span = rises ? to - x : x - to, step = rises ? std::int64_t{by} : -std::int64_t{by};
        if (test.stays == Relation::NotEqual && span % step != 0) return std::nullopt;
        const std::int64_t passes = is_strict ? (span - 1) / step + 1 : span / step + 1, last = x + passes * by;
        const std::int64_t lowest = test.with_sign ? std::numeric_limits<std::int32_t>::min() : 0, highest = test.with_sign ? std::numeric_limits<std::int32_t>::max() : std::numeric_limits<std::uint32_t>::max();
        return last < lowest || last > highest ? std::nullopt : std::optional(static_cast<std::uint32_t>(passes + more));
    }
    // ... with values that are not known.
    static bool can_be_counted(const Test& test, std::int32_t by, const Known& known) {
        switch (test.stays) {
        case Relation::NotEqual: return by == 1 || by == -1;
        case Relation::Less: return by > 0;
        case Relation::Greater: return by < 0;
        case Relation::LessEqual: case Relation::GreaterEqual: {
            if ((test.stays == Relation::LessEqual) != (by > 0) || by == 0) return false;
            if (test.with_sign) return true;
            // (without a sign it may go on for ever)
            const std::optional<std::int64_t> limit = test.limit == nullptr ? std::optional<std::int64_t>(0) : known.value_of(*test.limit);
            const std::uint32_t step = by > 0 ? static_cast<std::uint32_t>(by) : 0u - static_cast<std::uint32_t>(by);
            return limit && (by > 0 ? static_cast<std::uint32_t>(*limit) <= 0u - 1 - step : static_cast<std::uint32_t>(*limit) >= step);
        }
        default: return false;
        }
    }

    // --- what stands for the loop ---
    Node* number(std::uint32_t v) { return f_.constant(Type::U32, static_cast<std::int32_t>(v)); }
    Node* two(Op op, Node* a, Node* b) { return f_.make(op, Type::U32, a, b); }
    Node* limit_of(const Test& test) { return test.limit == nullptr ? number(0) : copy(f_, test.limit); }
    Node* first_of(const Test& test, const Known& known) {
        Sum sum;
        sum.variables[test.counter] = 1;
        sum.number = test.plus;
        return tree_of(f_, sum, known);
    }
    static bool is_number(const Node* n, std::uint32_t v) { return n->op == Op::Constant && static_cast<std::uint32_t>(n->value) == v; }
    // The passes, once the first test has been passed.
    Node* passes_of(const Test& test, std::int32_t by, const Known& known) {
        Node *first = first_of(test, known), *limit = limit_of(test);
        if (by < 0) std::swap(first, limit);
        const std::uint32_t step = by < 0 ? 0u - static_cast<std::uint32_t>(by) : static_cast<std::uint32_t>(by);
        const bool is_strict = test.stays != Relation::LessEqual && test.stays != Relation::GreaterEqual;
        const auto plus = [&](Node* n, std::uint32_t v) { return v == 0 ? n : two(Op::Add, n, number(v)); };
        Node* span = is_number(first, 0) ? limit : two(Op::Sub, limit, first);
        if (step == 1) return plus(span, is_strict ? 0 : 1);
        return plus(two(Op::Div, plus(span, is_strict ? 0u - 1 : 0), number(step)), 1);
    }
    // Whether the variable is read anywhere but in the loop.
    bool is_read(int local, std::size_t top, std::size_t end) const {
        for (std::size_t at = 0; at < f_.body.size(); ++at)
            if ((at < top || at > end) && f_.body[at].value != nullptr && reads(*f_.body[at].value, local)) return true;
        return false;
    }
    bool reads(const Node& n, int local) const {
        bool is = (n.op == Op::Load || n.op == Op::Update) && simple_.of(n) == local;
        each_below(n, [&](const Node& x) { is = is || reads(x, local); });
        return is;
    }

    void replace(std::size_t top, std::size_t end, bool asks_first, const Test& test, const Steps& after_test, std::optional<std::uint32_t> passes, const Known& known) {
        const auto by = static_cast<std::int32_t>(steps_[test.counter]);
        std::vector<Step> now;
        const auto put = [&](Kind kind, int label) {
            Step s;
            s.kind = kind;
            s.label = label;
            now.push_back(std::move(s));
        };
        const int out = asks_first ? f_.body[top + 1].label : -1;
        const bool asked = !after_test.empty();
        const int behind = asked ? f_.labels++ : out;
        Node* times = nullptr;
        if (passes) times = number(*passes);
        else {
            Node* first = first_of(test, known);
            if (test.stays != Relation::NotEqual && !(is_number(first, 0) && !test.with_sign && test.stays == Relation::Less && by == 1)) {
                const Type type = test.with_sign ? Type::I32 : Type::U32;
                Step s = evaluate(f_.make(Op::Compare, Type::I32, f_.make(Op::Cast, type, first), f_.make(Op::Cast, type, limit_of(test))));
                s.kind = Kind::Branch;
                s.value->relation = test.stays;
                s.when = false;
                s.label = behind;
                now.push_back(std::move(s));
            }
            const int counted = static_cast<int>(f_.locals.size());
            f_.locals.push_back({});
            now.push_back(evaluate(f_.make(Op::Assign, Type::U32, place_of(f_, counted), passes_of(test, by, known))));
            times = read(f_, counted);
        }
        for (const Store& s : stores_) now.push_back(evaluate(string_of(s, times, known)));
        const auto change = [&](const Steps& steps, Node* how_often) {
            for (const auto& [local, each] : steps) {
                if (each == 0 || !is_read(local, top, end)) continue;
                now.push_back(evaluate(add_to(f_, local, how_often->op == Op::Constant ? number(static_cast<std::uint32_t>(how_often->value) * each) : two(Op::Mul, copy(f_, how_often), number(each)))));
            }
        };
        change(steps_, times);
        if (asked) {
            put(Kind::Label, behind);
            change(after_test, number(1));
        }
        if (asks_first && !stands_at(f_, end + 1, out)) put(Kind::Jump, out);
        const auto at = f_.body.erase(f_.body.begin() + static_cast<std::ptrdiff_t>(top), f_.body.begin() + static_cast<std::ptrdiff_t>(end) + 1);
        f_.body.insert(at, now.begin(), now.end());
    }
    // `n` times the number.
    Node* product(const Node* n, std::uint32_t by) {
        if (n->op == Op::Constant) return number(static_cast<std::uint32_t>(n->value) * by);
        return by == 1 ? copy(f_, n) : two(Op::Mul, copy(f_, n), number(by));
    }
    Node* string_of(const Store& s, const Node* times, const Known& known) {
        const bool are_apart = s.value != nullptr || are_two(s.to, s.from);
        const bool downwards = s.downwards && !are_apart;
        // (it does not matter to these which end comes first)
        const auto begin_of = [&](Sum sum) {
            if (!s.downwards || downwards) return tree_of(f_, sum, known);
            const auto size = static_cast<std::uint32_t>(s.size);
            sum.number += size;
            if (times->op == Op::Constant) sum.number -= size * static_cast<std::uint32_t>(times->value);
            Node* n = tree_of(f_, sum, known);
            return times->op == Op::Constant ? n : two(Op::Sub, n, product(times, size));
        };
        const int unit = s.size % 4 == 0 ? 4 : s.size % 2 == 0 ? 2 : 1;
        Node* n = f_.make(s.value != nullptr ? Op::Fill : Op::Move, Type::Void, begin_of(s.to));
        n->c = product(times, static_cast<std::uint32_t>(s.size / unit));
        n->size = unit;
        n->downwards = downwards;
        n->in_fours = unit != 4 && are_apart && !f_.shortest && (n->c->op == Op::Constant || !f_.favour_size);
        n->b = s.value == nullptr ? begin_of(s.from) : filled_with(*s.value, unit, n->in_fours);
        return n;
    }
    Node* filled_with(const Node& value, int unit, bool in_fours) {
        if (const auto bits = pattern_of(value)) return number(*bits);
        const std::uint32_t over = !in_fours ? 1 : unit == 1 ? 0x01010101 : 0x00010001;
        if (unit == 4) return f_.make(Op::Cast, Type::U32, copy(f_, &value));
        const Type type = unit == 1 ? Type::U8 : Type::U16;
        if (value.op == Op::Constant) return number(static_cast<std::uint32_t>(as(type, value.value)) * over);
        Node* n = f_.make(Op::Cast, Type::U32, f_.make(Op::Cast, type, copy(f_, &value)));
        return over == 1 ? n : two(Op::Mul, n, number(over));
    }

    Function& f_;
    const Simple simple_;
    bool only_asks_ = false;
    std::set<int> changed_;
    std::set<SymbolId> globals_;
    Steps steps_;                    // how far the pass has come
    std::vector<Store> stores_;
};

const Node& same_word(const Node& n) { return n.op == Op::Cast && is_word(n.type) && is_word(n.a->type) ? same_word(*n.a) : n; }

}  // namespace

void plain_statements(Function& f) {
    for (std::size_t at = 0; at < f.body.size(); ++at)
        while (f.body[at].kind == Kind::Evaluate && f.body[at].value->op == Op::Comma) {
            Step first = f.body[at];
            first.value = f.body[at].value->a;
            f.body[at].value = f.body[at].value->b;
            f.body.insert(f.body.begin() + static_cast<std::ptrdiff_t>(at), first);
        }
    const Simple simple(f);
    for (Step& s : f.body) {
        if (s.kind != Kind::Evaluate || s.value->op != Op::Assign || !is_word(s.value->type) || simple.of(*s.value) < 0) continue;
        const Node& sum = same_word(*s.value->b);
        if (sum.op != Op::Add && sum.op != Op::Sub) continue;
        const Node *old = &same_word(*sum.a), *by = sum.b;
        if (sum.op == Op::Add && old->op == Op::Constant) old = &same_word(*std::exchange(by, old));
        if (old->op != Op::Load || simple.of(*old) != simple.of(*s.value) || by->op != Op::Constant || !is_word(by->type)) continue;
        Node* n = f.make(Op::Update, s.value->type, s.value->a, f.constant(by->type, by->value));
        n->binary = sum.op;
        n->wide = s.value->type;
        s.value = n;
    }
}

void use_strings(Function& f) {
    if (!f.scopes.empty()) return;      // (a filter or a handler would see the variables of a loop that is not done)
    while (Finder(f).one()) {}
}
bool has_strings(Function& f) {
    if (!f.scopes.empty()) return false;
    plain_statements(f);
    return Finder(f).finds();
}

}  // namespace cb::build::codegen32::whole
