// emulate/bit_solver.cpp -- see bit_solver.hpp. Circuit: the gates; Blaster: expressions into gates; Search: the SAT
// solver over the gates' clauses. A gate's number is its variable in the search, and a literal is the same number in all three:
// twice the gate, plus one for its opposite.
#include "emulate/bit_solver.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/error.hpp"

namespace cb::emulate::symbolic {

namespace {

using Lit = std::uint32_t;
using Bits = std::vector<Lit>;   // a bit-vector, the lowest bit first

constexpr Lit kFalse = 0, kTrue = 1;   // gate 0 is the constant
constexpr Lit flip(Lit l) { return l ^ 1u; }
constexpr std::uint32_t gate_of(Lit l) { return l >> 1; }
constexpr bool is_constant(Lit l) { return l <= kTrue; }

constexpr std::size_t kMostGates = 6'000'000;   // a larger circuit is not searched: the answer is Unknown

// ---- the circuit ------------------------------------------------------------------------------------------------

enum class Gate : std::uint8_t { Constant, Input, And, Xor, Choose, Majority };

struct Node {
    Gate kind = Gate::Input;
    std::array<Lit, 3> in{};   // And, Xor: two; Choose: which, then, else; Majority: three
    friend bool operator==(const Node&, const Node&) = default;
};

struct NodeHash {
    std::size_t operator()(const Node& n) const {
        std::uint64_t h = static_cast<std::uint64_t>(n.kind);
        for (Lit l : n.in) h = (h ^ l) * 0x9E3779B97F4A7C15ull, h ^= h >> 29;
        return static_cast<std::size_t>(h);
    }
};

class Circuit {
public:
    Circuit() { nodes_.push_back({Gate::Constant, {}}); }

    std::size_t size() const { return nodes_.size(); }
    const Node& node(std::uint32_t gate) const { return nodes_[gate]; }

    Lit input() {
        nodes_.push_back({Gate::Input, {}});
        return static_cast<Lit>((nodes_.size() - 1) * 2);
    }

    Lit both(Lit a, Lit b) {
        if (a > b) std::swap(a, b);
        if (a == kFalse || a == flip(b)) return kFalse;
        if (a == kTrue || a == b) return b;
        return made({Gate::And, {a, b, 0}});
    }
    Lit either(Lit a, Lit b) { return flip(both(flip(a), flip(b))); }

    Lit differ(Lit a, Lit b) {
        if (a > b) std::swap(a, b);
        if (is_constant(a)) return a == kTrue ? flip(b) : b;
        if (gate_of(a) == gate_of(b)) return a == b ? kFalse : kTrue;
        const Lit sign = (a ^ b) & 1u;
        return made({Gate::Xor, {a & ~1u, b & ~1u, 0}}) ^ sign;
    }

    Lit choose(Lit which, Lit yes, Lit no) {
        if (is_constant(which)) return which == kTrue ? yes : no;
        if ((which & 1u) != 0) which = flip(which), std::swap(yes, no);
        if (yes == no) return yes;
        if (yes == flip(no)) return differ(which, no);
        if (yes == kTrue || yes == which) return either(which, no);
        if (yes == kFalse || yes == flip(which)) return both(flip(which), no);
        if (no == kFalse || no == which) return both(which, yes);
        if (no == kTrue || no == flip(which)) return either(flip(which), yes);
        const Lit sign = yes & 1u;
        return made({Gate::Choose, {which, yes ^ sign, no ^ sign}}) ^ sign;
    }

    Lit majority(Lit a, Lit b, Lit c) {
        if (a > b) std::swap(a, b);
        if (b > c) std::swap(b, c);
        if (a > b) std::swap(a, b);
        if (is_constant(a)) return a == kTrue ? either(b, c) : both(b, c);
        if (gate_of(a) == gate_of(b)) return a == b ? a : c;
        if (gate_of(b) == gate_of(c)) return b == c ? b : a;
        const Lit sign = a & 1u;
        return made({Gate::Majority, {a ^ sign, b ^ sign, c ^ sign}}) ^ sign;
    }

private:
    Lit made(const Node& n) {
        const auto [at, fresh] = known_.try_emplace(n, static_cast<std::uint32_t>(nodes_.size()));
        if (fresh) nodes_.push_back(n);
        return at->second * 2;
    }

    std::vector<Node> nodes_;
    std::unordered_map<Node, std::uint32_t, NodeHash> known_;
};

// ---- expressions into gates ---------------------------------------------------------------------------------------

class Blaster {
public:
    explicit Blaster(Circuit& circuit) : c_(circuit) {}

    const Bits& bits(const Expr* root) {
        // (without recursion: a chain of expressions can be far deeper than the stack allows)
        std::vector<std::pair<const Expr*, bool>> stack{{root, false}};
        while (!stack.empty()) {
            const auto [e, expanded] = stack.back();
            stack.pop_back();
            if (memo_.contains(e)) continue;
            if (!expanded) {
                stack.emplace_back(e, true);
                for (std::size_t k = 3; k-- > 0;) {
                    if (e->arg[k] != nullptr && !memo_.contains(e->arg[k])) stack.emplace_back(e->arg[k], false);
                }
                continue;
            }
            memo_.emplace(e, made(e));
        }
        return memo_.at(root);
    }

    // The bits of input `name`, or null when no expression has had it.
    const Bits* input(std::string_view name, std::uint32_t width) const {
        const auto at = inputs_.find(std::pair<std::string, std::uint32_t>(name, width));
        return at == inputs_.end() ? nullptr : &at->second;
    }

private:
    Bits made(const Expr* e);

    Bits constant(std::uint64_t value, std::size_t width) const {
        Bits r(width, kFalse);
        for (std::size_t k = 0; k < width && k < 64; ++k) r[k] = ((value >> k) & 1u) != 0 ? kTrue : kFalse;
        return r;
    }
    static Bits opposite(Bits a) {
        for (Lit& l : a) l = flip(l);
        return a;
    }
    static bool all_constant(const Bits& a) { return std::all_of(a.begin(), a.end(), is_constant); }
    static Bits resized(Bits a, std::size_t width, Lit fill = kFalse) {
        a.resize(width, fill);
        return a;
    }

    Bits sum(const Bits& a, const Bits& b, Lit carry = kFalse) {
        Bits r(a.size());
        for (std::size_t k = 0; k < a.size(); ++k) {
            r[k] = c_.differ(c_.differ(a[k], b[k]), carry);
            carry = c_.majority(a[k], b[k], carry);
        }
        return r;
    }
    Bits difference(const Bits& a, const Bits& b) { return sum(a, opposite(b), kTrue); }
    Bits negative(const Bits& a) { return sum(Bits(a.size(), kFalse), opposite(a), kTrue); }
    Bits chosen(Lit which, const Bits& yes, const Bits& no) {
        Bits r(yes.size());
        for (std::size_t k = 0; k < r.size(); ++k) r[k] = c_.choose(which, yes[k], no[k]);
        return r;
    }

    Lit any(Bits a) {   // (as a balanced tree: the search reaches the conclusion in fewer steps)
        if (a.empty()) return kFalse;
        while (a.size() > 1) {
            Bits half;
            for (std::size_t k = 0; k + 1 < a.size(); k += 2) half.push_back(c_.either(a[k], a[k + 1]));
            if (a.size() % 2 != 0) half.push_back(a.back());
            a = std::move(half);
        }
        return a[0];
    }
    Lit equal(const Bits& a, const Bits& b) {
        Bits r(a.size());
        for (std::size_t k = 0; k < r.size(); ++k) r[k] = c_.differ(a[k], b[k]);
        return flip(any(std::move(r)));
    }
    Lit below(const Bits& a, const Bits& b) {
        Lit r = kFalse;
        for (std::size_t k = 0; k < a.size(); ++k) r = c_.majority(flip(a[k]), b[k], r);
        return r;
    }
    Lit signed_below(Bits a, Bits b) {
        a.back() = flip(a.back());
        b.back() = flip(b.back());
        return below(a, b);
    }

    Bits product(Bits a, Bits b);
    std::pair<Bits, Bits> quotient(const Bits& a, const Bits& b);
    Bits shifted(Op op, Bits a, const Bits& by);
    Bits count(const Bits& a, std::size_t from, std::size_t to);

    Circuit& c_;
    std::unordered_map<const Expr*, Bits> memo_;
    std::map<std::pair<std::string, std::uint32_t>, Bits> inputs_;
};

Bits Blaster::product(Bits a, Bits b) {
    const std::size_t width = a.size();
    if (all_constant(a)) std::swap(a, b);
    Bits r(width, kFalse);
    auto up = [&](std::size_t by) {
        Bits s(width, kFalse);
        for (std::size_t k = by; k < width; ++k) s[k] = a[k - by];
        return s;
    };
    if (all_constant(b)) {
        // a run of ones is one addition and one subtraction (x * 15 = x * 16 - x)
        bool carry = false;
        for (std::size_t k = 0; k < width; ++k) {
            const int digit = (b[k] == kTrue ? 1 : 0) + (carry ? 1 : 0);
            const bool next = k + 1 < width && b[k + 1] == kTrue;
            carry = digit == 2 || (digit == 1 && next);
            if (digit == 1) r = next ? difference(r, up(k)) : sum(r, up(k));
        }
        return r;
    }
    for (std::size_t k = 0; k < width; ++k) {
        Bits row = up(k);
        for (Lit& l : row) l = c_.both(l, b[k]);
        r = sum(r, row);
    }
    return r;
}

// Unsigned division bit by bit; by zero every step "fits", which gives SMT-LIB's all ones and the dividend.
std::pair<Bits, Bits> Blaster::quotient(const Bits& a, const Bits& b) {
    const std::size_t width = a.size();
    if (all_constant(b) && std::count(b.begin(), b.end(), kTrue) == 1) {
        const std::size_t by = static_cast<std::size_t>(std::find(b.begin(), b.end(), kTrue) - b.begin());
        Bits q(width, kFalse), r(width, kFalse);
        for (std::size_t k = 0; k < width; ++k) (k < by ? r[k] : q[k - by]) = a[k];
        return {q, r};
    }
    Bits q(width, kFalse), rest(width + 1, kFalse);
    const Bits divisor = resized(b, width + 1);
    for (std::size_t k = width; k-- > 0;) {
        rest.insert(rest.begin(), a[k]);
        rest.pop_back();
        q[k] = flip(below(rest, divisor));
        rest = chosen(q[k], difference(rest, divisor), rest);
    }
    rest.pop_back();
    return {q, rest};
}

Bits Blaster::shifted(Op op, Bits a, const Bits& by) {
    const std::size_t width = a.size();
    const Lit fill = op == Op::AShr ? a.back() : kFalse;
    std::size_t stage = 0;
    for (; stage < by.size() && (std::size_t{1} << stage) < width; ++stage) {
        const std::size_t step = std::size_t{1} << stage;
        Bits moved(width, fill);
        for (std::size_t k = 0; k < width; ++k) {
            if (op == Op::Shl ? k >= step : k + step < width) moved[k] = op == Op::Shl ? a[k - step] : a[k + step];
        }
        a = chosen(by[stage], moved, a);
    }
    return chosen(any(Bits(by.begin() + static_cast<std::ptrdiff_t>(stage), by.end())), Bits(width, fill), a);
}

Bits Blaster::count(const Bits& a, std::size_t from, std::size_t to) {
    if (to - from == 1) return {a[from]};
    const std::size_t middle = from + (to - from) / 2;
    Bits low = count(a, from, middle), high = count(a, middle, to);
    const std::size_t width = std::max(low.size(), high.size()) + 1;
    return sum(resized(std::move(low), width), resized(std::move(high), width));
}

Bits Blaster::made(const Expr* e) {
    static const Bits none;
    const Bits& a = e->arg[0] != nullptr ? memo_.at(e->arg[0]) : none;
    const Bits& b = e->arg[1] != nullptr ? memo_.at(e->arg[1]) : none;
    const bool of_two = (e->op >= Op::Add && e->op <= Op::SRem) || (e->op >= Op::Shl && e->op <= Op::AShr) ||
                        (e->op >= Op::Eq && e->op <= Op::SLe);
    if (of_two) {
        CB_ASSERT(!a.empty() && a.size() == b.size(), std::format("{}: operands of {} and {} bits", to_text(e->op), a.size(), b.size()));
    }
    switch (e->op) {
        case Op::Var: {
            Bits& known = inputs_[{std::string(e->name), e->bits}];
            if (known.empty()) {
                for (std::uint32_t k = 0; k < e->bits; ++k) known.push_back(c_.input());
            }
            return known;
        }
        case Op::Const: return constant(e->value, e->bits);
        case Op::Add: return sum(a, b);
        case Op::Sub: return difference(a, b);
        case Op::And: case Op::Or: case Op::Xor: {
            Bits r(a.size());
            for (std::size_t k = 0; k < r.size(); ++k) {
                r[k] = e->op == Op::And ? c_.both(a[k], b[k]) : e->op == Op::Or ? c_.either(a[k], b[k]) : c_.differ(a[k], b[k]);
            }
            return r;
        }
        case Op::Mul: return product(a, b);
        case Op::UDiv: return quotient(a, b).first;
        case Op::URem: return quotient(a, b).second;
        case Op::SDiv: case Op::SRem: {
            const Lit a_negative = a.back(), b_negative = b.back();
            auto [q, r] = quotient(chosen(a_negative, negative(a), a), chosen(b_negative, negative(b), b));
            if (e->op == Op::SRem) return chosen(a_negative, negative(r), r);
            return chosen(c_.differ(a_negative, b_negative), negative(q), q);
        }
        case Op::Neg: return negative(a);
        case Op::Not: return opposite(a);
        case Op::Shl: case Op::LShr: case Op::AShr: return shifted(e->op, a, b);
        case Op::ZExt: case Op::SExt:
            CB_ASSERT(!a.empty() && e->bits >= a.size(), "an extension to fewer bits");
            return resized(a, e->bits, e->op == Op::SExt ? a.back() : kFalse);
        case Op::Extract:
            CB_ASSERT(std::size_t{e->lo} + e->bits <= a.size(), "extract past the end");
            return Bits(a.begin() + e->lo, a.begin() + e->lo + e->bits);
        case Op::Concat: {
            Bits r = b;
            r.insert(r.end(), a.begin(), a.end());
            return r;
        }
        case Op::Ite: {
            const Bits& no = memo_.at(e->arg[2]);
            CB_ASSERT(b.size() == no.size(), std::format("ite: values of {} and {} bits", b.size(), no.size()));
            return chosen(a[0], b, no);
        }
        case Op::PopCount: return resized(count(a, 0, a.size()), e->bits);
        case Op::Bool: return resized(a, e->bits);
        case Op::Eq: return {equal(a, b)};
        case Op::ULt: return {below(a, b)};
        case Op::ULe: return {flip(below(b, a))};
        case Op::SLt: return {signed_below(a, b)};
        case Op::SLe: return {flip(signed_below(b, a))};
        case Op::BNot: return {flip(a[0])};
        case Op::BAnd: return {c_.both(a[0], b[0])};
        case Op::BOr: return {c_.either(a[0], b[0])};
        case Op::BXor: return {c_.differ(a[0], b[0])};
        case Op::Nz: return {any(a)};
        case Op::True: return {kTrue};
    }
    throw InternalError(std::format("no circuit for {}", to_text(e->op)));
}

// ---- the search ----------------------------------------------------------------------------------------------------

// A CDCL solver: two watched literals a clause, first-UIP learning with minimisation, the variables of the latest
// conflicts first, saved phases, Luby restarts, the clauses of the widest learning thrown away as they grow.
class Search {
public:
    explicit Search(const Circuit& circuit) : circuit_(circuit) {}

    using Answer = BitSolver::Answer;
    Answer check(std::span<const Lit> assumed, std::uint64_t steps);

    // In the last Sat answer: the literal's value, or nothing when the question was not about its gate.
    std::optional<bool> model(Lit l) const {
        const std::uint32_t v = gate_of(l);
        if (v >= model_.size() || model_[v] == kOpen) return std::nullopt;
        return (model_[v] ^ (l & 1u)) == 1;
    }

    std::uint64_t steps = 0, conflicts = 0, decisions = 0;

private:
    using Clause = std::uint32_t;                      // where it is in `arena_`: its size, its width when learned (0: a gate's), its literals
    static constexpr Clause kNone = ~0u;
    static constexpr std::uint32_t kHead = 2;
    static constexpr std::uint8_t kOpen = 2;
    struct Watch {
        Clause clause;
        Lit other;                                     // another literal of the clause: when it is true the clause need not be read
    };

    std::uint8_t of(Lit l) const { return value_[gate_of(l)] == kOpen ? kOpen : static_cast<std::uint8_t>(value_[gate_of(l)] ^ (l & 1u)); }
    std::uint32_t level() const { return static_cast<std::uint32_t>(starts_.size()); }

    void grow();
    void define(std::uint32_t gate);
    void look_at(std::span<const Lit> roots);
    void add(std::initializer_list<Lit> literals);
    Clause store(std::span<const Lit> literals, std::uint32_t width);
    void watch(Clause c);
    void assign(Lit l, Clause why);
    Clause propagate();
    void undo(std::uint32_t to);
    void learn(Clause conflict, std::vector<Lit>& out, std::uint32_t& back_to, std::uint32_t& width);
    bool follows(Lit l);
    void bump(std::uint32_t v);
    void forget();

    // the open variables of the question, the most active on top
    bool before(std::uint32_t a, std::uint32_t b) const { return activity_[a] != activity_[b] ? activity_[a] > activity_[b] : a > b; }
    void raise(std::size_t at);
    void lower(std::size_t at);
    void enqueue(std::uint32_t v);
    std::uint32_t dequeue();

    const Circuit& circuit_;
    std::vector<std::uint32_t> arena_;
    std::vector<std::vector<Watch>> watches_;          // by the literal that became false
    std::vector<std::uint8_t> value_, phase_, seen_, defined_, model_;
    std::vector<std::uint32_t> level_, asked_;         // asked_: the question (its number) a variable was last part of
    std::vector<Clause> why_;
    std::vector<Lit> trail_;
    std::vector<std::uint32_t> starts_;
    std::size_t next_ = 0;
    std::vector<std::uint64_t> activity_;
    std::uint64_t bump_ = 1u << 10;
    std::vector<std::uint32_t> heap_, place_;
    std::uint32_t question_ = 0;
    std::size_t learned_ = 0, most_learned_ = 4000;
    std::vector<Lit> clear_, walk_;
};

void Search::grow() {
    const std::size_t n = circuit_.size();
    if (value_.size() >= n) return;
    watches_.resize(2 * n);
    value_.resize(n, kOpen);
    phase_.resize(n, 0);
    seen_.resize(n, 0);
    defined_.resize(n, 0);
    level_.resize(n, 0);
    asked_.resize(n, 0);
    why_.resize(n, kNone);
    activity_.resize(n, 0);
    place_.resize(n, kNone);
}

Search::Clause Search::store(std::span<const Lit> literals, std::uint32_t width) {
    const Clause c = static_cast<Clause>(arena_.size());
    arena_.push_back(static_cast<std::uint32_t>(literals.size()));
    arena_.push_back(width);
    arena_.insert(arena_.end(), literals.begin(), literals.end());
    if (width != 0) ++learned_;
    watch(c);
    return c;
}

void Search::watch(Clause c) {
    const Lit a = arena_[c + kHead], b = arena_[c + kHead + 1];
    watches_[a].push_back({c, b});
    watches_[b].push_back({c, a});
}

// A gate's clause, at level 0: without the literals known false, and not at all when one is known true.
void Search::add(std::initializer_list<Lit> literals) {
    std::array<Lit, 4> left{};
    std::size_t n = 0;
    for (Lit l : literals) {
        if (of(l) == 1) return;
        if (of(l) == kOpen) left[n++] = l;
    }
    CB_ASSERT(n != 0, "the gates contradict each other");
    if (n == 1) assign(left[0], kNone);
    else store(std::span(left.data(), n), 0);
}

void Search::define(std::uint32_t gate) {
    if (defined_[gate] != 0) return;
    defined_[gate] = 1;
    const Node& n = circuit_.node(gate);
    const Lit g = gate * 2, ng = flip(g);
    const auto [a, b, c] = n.in;
    const Lit na = flip(a), nb = flip(b), nc = flip(c);
    switch (n.kind) {
        case Gate::Constant: add({ng}); break;
        case Gate::Input: break;
        case Gate::And: add({ng, a}), add({ng, b}), add({g, na, nb}); break;
        case Gate::Xor: add({ng, a, b}), add({ng, na, nb}), add({g, na, b}), add({g, a, nb}); break;
        case Gate::Choose:   // (the last two follow from the others; with them the value is known before the choice)
            add({ng, na, b}), add({g, na, nb}), add({ng, a, c}), add({g, a, nc}), add({ng, b, c}), add({g, nb, nc});
            break;
        case Gate::Majority:
            add({ng, a, b}), add({ng, a, c}), add({ng, b, c}), add({g, na, nb}), add({g, na, nc}), add({g, nb, nc});
            break;
    }
}

// The variables of the question: the gates under its conditions, each with its clauses.
void Search::look_at(std::span<const Lit> roots) {
    ++question_;
    for (std::uint32_t v : heap_) place_[v] = kNone;
    heap_.clear();
    std::vector<std::uint32_t> stack;
    auto visit = [&](Lit l) {
        const std::uint32_t v = gate_of(l);
        if (asked_[v] == question_) return;
        asked_[v] = question_;
        stack.push_back(v);
    };
    for (Lit l : roots) visit(l);
    while (!stack.empty()) {
        const std::uint32_t v = stack.back();
        stack.pop_back();
        define(v);
        if (value_[v] == kOpen) enqueue(v);
        const Node& n = circuit_.node(v);
        if (n.kind == Gate::Constant || n.kind == Gate::Input) continue;
        visit(n.in[0]);
        visit(n.in[1]);
        if (n.kind == Gate::Choose || n.kind == Gate::Majority) visit(n.in[2]);
    }
}

void Search::assign(Lit l, Clause why) {
    const std::uint32_t v = gate_of(l);
    value_[v] = static_cast<std::uint8_t>((l & 1u) ^ 1u);
    level_[v] = level();
    why_[v] = why;
    trail_.push_back(l);
}

Search::Clause Search::propagate() {
    while (next_ < trail_.size()) {
        const Lit gone = flip(trail_[next_++]);
        std::vector<Watch>& list = watches_[gone];
        std::size_t kept = 0;
        steps += list.size() + 1;
        for (std::size_t k = 0; k < list.size(); ++k) {
            const Watch w = list[k];
            if (of(w.other) == 1) {
                list[kept++] = w;
                continue;
            }
            std::uint32_t* lits = &arena_[w.clause + kHead];
            const std::uint32_t size = arena_[w.clause];
            if (lits[0] == gone) std::swap(lits[0], lits[1]);
            const Lit first = lits[0];
            if (first != w.other && of(first) == 1) {
                list[kept++] = {w.clause, first};
                continue;
            }
            bool moved = false;
            for (std::uint32_t j = 2; j < size; ++j) {
                if (of(lits[j]) == 0) continue;
                std::swap(lits[1], lits[j]);
                watches_[lits[1]].push_back({w.clause, first});
                moved = true;
                break;
            }
            if (moved) continue;
            list[kept++] = {w.clause, first};
            if (of(first) == 0) {
                for (++k; k < list.size(); ++k) list[kept++] = list[k];
                list.resize(kept);
                return w.clause;
            }
            assign(first, w.clause);
        }
        list.resize(kept);
    }
    return kNone;
}

void Search::undo(std::uint32_t to) {
    if (level() <= to) return;
    for (std::size_t k = trail_.size(); k-- > starts_[to];) {
        const std::uint32_t v = gate_of(trail_[k]);
        phase_[v] = value_[v];
        value_[v] = kOpen;
        if (asked_[v] == question_) enqueue(v);
    }
    trail_.resize(starts_[to]);
    starts_.resize(to);
    next_ = trail_.size();
}

void Search::bump(std::uint32_t v) {
    activity_[v] += bump_;
    if (activity_[v] >= std::uint64_t{1} << 60) {
        for (std::uint64_t& a : activity_) a >>= 40;
        bump_ = std::max<std::uint64_t>(bump_ >> 40, 1u << 10);
        // (scaled down two variables can become equal: the heap is put in order again)
        for (std::size_t k = heap_.size() / 2; k-- > 0;) lower(k);
    }
    if (place_[v] != kNone) raise(place_[v]);
}

// Whether `l` of the clause being learned follows from the clause's others, so that it can be left out.
bool Search::follows(Lit l) {
    walk_.assign(1, l);
    const std::size_t clean = clear_.size();
    while (!walk_.empty()) {
        const Clause why = why_[gate_of(walk_.back())];
        walk_.pop_back();
        const std::uint32_t size = arena_[why];
        steps += 1;
        for (std::uint32_t k = 1; k < size; ++k) {
            const Lit q = arena_[why + kHead + k];
            const std::uint32_t v = gate_of(q);
            if (seen_[v] != 0 || level_[v] == 0) continue;
            if (why_[v] == kNone) {
                for (std::size_t j = clean; j < clear_.size(); ++j) seen_[gate_of(clear_[j])] = 0;
                clear_.resize(clean);
                return false;
            }
            seen_[v] = 1;
            clear_.push_back(q);
            walk_.push_back(q);
        }
    }
    return true;
}

void Search::learn(Clause conflict, std::vector<Lit>& out, std::uint32_t& back_to, std::uint32_t& width) {
    out.assign(1, 0);
    clear_.clear();
    std::uint32_t open = 0;
    std::size_t at = trail_.size();
    Lit pivot = 0;
    Clause c = conflict;
    for (bool first = true;; first = false) {
        const std::uint32_t size = arena_[c];
        steps += size;
        for (std::uint32_t k = first ? 0 : 1; k < size; ++k) {
            const Lit q = arena_[c + kHead + k];
            const std::uint32_t v = gate_of(q);
            if (seen_[v] != 0 || level_[v] == 0) continue;
            seen_[v] = 1;
            clear_.push_back(q);
            bump(v);
            if (level_[v] == level()) ++open;
            else out.push_back(q);
        }
        while (seen_[gate_of(trail_[--at])] == 0) {}
        pivot = trail_[at];
        if (--open == 0) break;
        c = why_[gate_of(pivot)];
    }
    out[0] = flip(pivot);

    std::size_t kept = 1;
    for (std::size_t k = 1; k < out.size(); ++k) {
        if (why_[gate_of(out[k])] == kNone || !follows(out[k])) out[kept++] = out[k];
    }
    out.resize(kept);
    for (Lit l : clear_) seen_[gate_of(l)] = 0;

    back_to = 0;
    std::vector<std::uint32_t> levels;
    for (std::size_t k = 1; k < out.size(); ++k) {
        const std::uint32_t l = level_[gate_of(out[k])];
        levels.push_back(l);
        if (l > back_to) back_to = l, std::swap(out[1], out[k]);
    }
    std::sort(levels.begin(), levels.end());
    width = 1 + static_cast<std::uint32_t>(std::unique(levels.begin(), levels.end()) - levels.begin());
    bump_ += bump_ >> 4;
}

// Half of what was learned goes, the clauses over the most levels first; at level 0, where no clause is a reason any more.
void Search::forget() {
    std::vector<std::uint32_t> widths;
    for (Clause c = 0; c < arena_.size(); c += kHead + arena_[c]) {
        if (arena_[c + 1] != 0) widths.push_back(arena_[c + 1]);
    }
    const auto middle = widths.begin() + static_cast<std::ptrdiff_t>(widths.size() / 2);
    std::nth_element(widths.begin(), middle, widths.end());
    const std::uint32_t most = std::max<std::uint32_t>(*middle, 3);
    std::vector<std::uint32_t> old = std::move(arena_);
    arena_.clear();
    for (std::vector<Watch>& w : watches_) w.clear();
    learned_ = 0;
    for (std::size_t c = 0; c < old.size(); c += kHead + old[c]) {
        const std::span<Lit> lits(&old[c + kHead], old[c]);
        if (old[c + 1] >= most && old[c + 1] > 2) continue;
        if (std::any_of(lits.begin(), lits.end(), [&](Lit l) { return of(l) == 1; })) continue;
        // (nothing is left to propagate at level 0: a clause that is not true has two open literals at least)
        std::stable_partition(lits.begin(), lits.end(), [&](Lit l) { return of(l) == kOpen; });
        store(lits, old[c + 1]);
    }
    for (Lit l : trail_) why_[gate_of(l)] = kNone;
    steps += old.size() / 8;
    most_learned_ += 500;
}

void Search::raise(std::size_t at) {
    const std::uint32_t v = heap_[at];
    while (at > 0 && before(v, heap_[(at - 1) / 2])) {
        heap_[at] = heap_[(at - 1) / 2];
        place_[heap_[at]] = static_cast<std::uint32_t>(at);
        at = (at - 1) / 2;
    }
    heap_[at] = v;
    place_[v] = static_cast<std::uint32_t>(at);
}

void Search::lower(std::size_t at) {
    const std::uint32_t v = heap_[at];
    for (std::size_t child; (child = 2 * at + 1) < heap_.size(); at = child) {
        if (child + 1 < heap_.size() && before(heap_[child + 1], heap_[child])) ++child;
        if (!before(heap_[child], v)) break;
        heap_[at] = heap_[child];
        place_[heap_[at]] = static_cast<std::uint32_t>(at);
    }
    heap_[at] = v;
    place_[v] = static_cast<std::uint32_t>(at);
}

void Search::enqueue(std::uint32_t v) {
    if (place_[v] != kNone) return;
    heap_.push_back(v);
    raise(heap_.size() - 1);
}

std::uint32_t Search::dequeue() {
    const std::uint32_t top = heap_[0];
    place_[top] = kNone;
    const std::uint32_t last = heap_.back();
    heap_.pop_back();
    if (!heap_.empty()) {
        heap_[0] = last;
        lower(0);
    }
    return top;
}

// 1 1 2 1 1 2 4 1 1 2 1 1 2 4 8 ...
std::uint64_t luby(std::uint64_t i) {
    for (;;) {
        const std::uint64_t whole = std::bit_ceil(i + 2) - 1;   // the shortest 2^k - 1 that holds place i
        if (i + 1 == whole) return (whole + 1) / 2;
        i -= (whole - 1) / 2;
    }
}

Search::Answer Search::check(std::span<const Lit> assumed, std::uint64_t limit) {
    model_.clear();
    if (circuit_.size() > kMostGates) return Answer::Unknown;
    undo(0);
    grow();
    look_at(assumed);
    const std::uint64_t end = steps + limit;
    if (propagate() != kNone) throw InternalError("the gates contradict each other");

    std::vector<Lit> clause;
    for (std::uint64_t round = 0;; ++round) {
        if (learned_ > most_learned_) {
            undo(0);
            forget();
        }
        undo(static_cast<std::uint32_t>(assumed.size()));   // (a restart keeps what the conditions themselves imply)
        for (std::uint64_t left = 100 * luby(round); left > 0;) {
            const Clause conflict = propagate();
            if (conflict != kNone) {
                ++conflicts;
                --left;
                if (level() == 0) throw InternalError("the gates contradict each other");
                std::uint32_t back_to = 0, width = 0;
                learn(conflict, clause, back_to, width);
                undo(back_to);
                assign(clause[0], clause.size() == 1 ? kNone : store(clause, width));
                continue;
            }
            if (steps > end) {
                undo(0);
                return Answer::Unknown;
            }
            Lit pick = 0;
            bool found = false;
            while (!found && level() < assumed.size()) {
                const Lit l = assumed[level()];
                if (of(l) == 0) {
                    undo(0);
                    return Answer::Unsat;
                }
                if (of(l) == kOpen) pick = l, found = true;
                else starts_.push_back(static_cast<std::uint32_t>(trail_.size()));   // (holds already: a level of its own all the same)
            }
            while (!found && !heap_.empty()) {
                const std::uint32_t v = dequeue();
                if (value_[v] == kOpen) pick = v * 2 + (phase_[v] == 1 ? 0u : 1u), found = true;
            }
            if (!found) {
                model_.assign(value_.size(), kOpen);
                for (std::size_t v = 0; v < value_.size(); ++v) {
                    if (asked_[v] == question_) model_[v] = value_[v];
                }
                undo(0);
                return Answer::Sat;
            }
            ++decisions;
            starts_.push_back(static_cast<std::uint32_t>(trail_.size()));
            assign(pick, kNone);
        }
    }
}

}  // namespace

// ---- the face --------------------------------------------------------------------------------------------------------

struct BitSolver::State {
    Circuit circuit;
    Blaster blaster{circuit};
    Search search{circuit};
};

BitSolver::BitSolver() : state_(std::make_unique<State>()) {}
BitSolver::~BitSolver() = default;

BitSolver::Literal BitSolver::literal(const Expr* condition) {
    CB_ASSERT(is_condition(condition->op), std::format("{} is no condition", to_text(condition->op)));
    return state_->blaster.bits(condition)[0];
}

BitSolver::Answer BitSolver::check(std::span<const Literal> conditions, std::uint64_t steps) {
    return state_->search.check(conditions, steps);
}

std::optional<std::uint64_t> BitSolver::value(std::string_view name, std::uint32_t bits, std::uint64_t otherwise) const {
    const Bits* input = state_->blaster.input(name, bits);
    if (input == nullptr || bits > 64) return std::nullopt;
    std::uint64_t r = otherwise;
    bool any = false;
    for (std::uint32_t k = 0; k < bits; ++k) {
        const std::optional<bool> bit = state_->search.model((*input)[k]);
        if (!bit) continue;
        any = true;
        r = (r & ~(std::uint64_t{1} << k)) | (std::uint64_t{*bit} << k);
    }
    if (bits < 64) r &= (std::uint64_t{1} << bits) - 1;
    return any ? std::optional(r) : std::nullopt;
}

BitSolver::Counts BitSolver::counts() const {
    return {state_->circuit.size(), state_->search.steps, state_->search.conflicts, state_->search.decisions};
}

}  // namespace cb::emulate::symbolic
