#include "build/codegen16/in_order.hpp"

#include <algorithm>
#include <compare>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {
namespace {

// Where a value that is just read stands among others.
struct Rank {
    enum class Kind : std::uint8_t { Global, Local, Pointed };   // Pointed: what a variable points to
    Kind kind = Kind::Global;
    std::int32_t offset = 0;   // Pointed: from where the variable points
    Kind base = Kind::Global;
    int declared = 0;
    std::int32_t place = 0;    // in a record
    bool is_passed = false;    // in a register
    auto operator<=>(const Rank&) const = default;
};

class Sorter {
public:
    explicit Sorter(Function& function) : f_(function) {}

    void run() {
        for (const Step& s : f_.body)
            if (s.value) sort(*s.value);
    }

private:
    static bool is_chain(Op op) { return op == Op::Add || op == Op::Mul || op == Op::And || op == Op::Or || op == Op::Xor; }

    std::optional<Rank> of_address(const Node& e) const {
        Rank r;
        r.place = e.value;
        if (e.op == Op::LocalAddress) {
            const Local& l = f_.locals[static_cast<std::size_t>(e.local)];
            r.kind = r.base = Rank::Kind::Local;
            r.declared = l.declared;
            r.is_passed = l.passed >= 0;
            return r;
        }
        if (e.op != Op::GlobalAddress || e.symbol == 0 || e.symbol > f_.declared.size()) return std::nullopt;
        r.declared = f_.declared[e.symbol - 1];
        return r;
    }
    // Nothing for what is worked out, and for what has to be read when its turn comes.
    std::optional<Rank> rank(const Node& e) const {
        if (e.op != Op::Load || e.is_volatile) return std::nullopt;
        const Node* at = e.a;
        std::int32_t offset = 0;
        if (at->op == Op::Add && at->b->op == Op::Constant) {
            offset = at->b->value;
            at = at->a;
        }
        if (at->op != Op::Load) return of_address(*at);
        if (at->is_volatile) return std::nullopt;
        std::optional<Rank> r = of_address(*at->a);
        if (r) {
            r->kind = Rank::Kind::Pointed;
            r->offset = offset;
        }
        return r;
    }

    // A sum of what is just read stands where the last of it would.
    std::optional<Rank> highest(const Node& e) const {
        if (e.op != Op::Add) return rank(e);
        const auto x = highest(*e.a), y = highest(*e.b);
        return x && y ? std::max(x, y) : std::nullopt;
    }

    static void gather(Node& e, Op op, Type type, std::vector<Node**>& leaves) {
        for (Node** k : {&e.a, &e.b}) {
            if ((*k)->op == op && (*k)->type == type) gather(**k, op, type, leaves);
            else leaves.push_back(k);
        }
    }

    void sort(Node& e) {
        if (e.op == Op::Compare || (is_chain(e.op) && !e.in_place)) order(e);
        for (Node* k : {e.a, e.b, e.c})
            if (k) sort(*k);
        for (Node* k : e.arguments) sort(*k);
    }
    void order(Node& e) {
        const Node &a = *e.a, &b = *e.b;
        const bool both_wider = a.op == Op::Cast && b.op == Op::Cast && a.type == b.type && a.a->type == b.a->type;
        auto x = both_wider ? rank(*a.a) : rank(a), y = both_wider ? rank(*b.a) : rank(b);
        if (!x && !y && e.op != Op::Add) {
            x = highest(a);
            y = highest(b);
        }
        if (x && y) {
            // (one that is passed in a register comes before what is outside the function)
            const bool passed_first = (x->is_passed && y->kind == Rank::Kind::Global) || (y->is_passed && x->kind == Rank::Kind::Global);
            if ((passed_first ? x->is_passed : *x <= *y) || (x->kind == Rank::Kind::Pointed) != (y->kind == Rank::Kind::Pointed)) return;
            std::swap(e.a, e.b);
            if (e.op == Op::Compare) e.relation = swapped(e.relation);
            return;
        }
        if (e.op == Op::Compare || e.type == Type::Far) return;
        // three or more: those that are just read change places among themselves
        std::vector<Node**> leaves;
        gather(e, e.op, e.type, leaves);
        std::vector<std::pair<Rank, Node*>> known;
        for (Node** leaf : leaves)
            if (const auto r = rank(**leaf)) known.emplace_back(*r, *leaf);
        if (leaves.size() < 3 || known.size() < 2) return;
        std::ranges::stable_sort(known, [](const auto& p, const auto& q) { return p.first < q.first; });
        // (a sum is worked out from its end on, anything else from its innermost pair on, the second of the two first)
        if (e.op != Op::Add || size_of(e.type) == 4) {
            if (leaves.size() != known.size() || !is_left_deep(e)) return;
            std::ranges::reverse(known);
            std::swap(known[0], known[1]);
        }
        std::size_t next = 0;
        for (Node** leaf : leaves)
            if (rank(**leaf)) *leaf = known[next++].second;
    }
    static bool is_left_deep(const Node& e) {
        const Node* n = &e;
        while (n->a->op == e.op && n->a->type == e.type) {
            if (n->b->op == e.op) return false;
            n = n->a;
        }
        return n->b->op != e.op;
    }

    Function& f_;
};

}  // namespace

void put_in_order(Function& function) { Sorter(function).run(); }

}  // namespace cb::build::codegen16
