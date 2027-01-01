#include "build/codegen32/whole_known.hpp"

#include <algorithm>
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

bool is_number(const Node& n) { return n.op == Op::Constant && is_small(n.type); }
bool changes_something(const Node& n) {
    switch (n.op) {
    case Op::Assign: case Op::Update: case Op::Call: case Op::InPlace: case Op::Alloca: case Op::State: case Op::RunCleanup: case Op::Fill: case Op::Move: case Op::MakeArgument: return true;
    default: break;
    }
    bool does = n.is_volatile;
    each_below(n, [&](const Node& x) { does = does || changes_something(x); });
    return does;
}

class Numbers {
public:
    explicit Numbers(Function& f) : f_(f), simple_(f), named_in_code_(f.locals.size(), false) {}

    void run() {
        if (!f_.scopes.empty() || f_.cpp_frame || f_.returns_twice || !looks_at_code()) return;
        for (int round = 0; round < kRounds; ++round) {
            is_changed_ = false;
            find_at_labels();
            Values now;
            for (Step& s : f_.body) {
                if (s.kind == Kind::Label) now = std::move(at_label_[s.label]);
                if (s.value == nullptr) continue;
                forget_written(*s.value, now);
                if (s.kind == Kind::Evaluate) write_out(*s.value, now);
                if (s.kind != Kind::Switch) put(s.value, now);      // (2.0 decides no switch)
                remember(*s.value, now);
            }
            decide();
            if (!is_changed_) return;
        }
    }

private:
    // By each variable the number that the only store that reaches here puts in it. The node says which store that is.
    using Values = std::map<int, const Node*>;

    // False: assembly in the function has jumps in it or is jumped into.
    bool looks_at_code() {
        for (const Node& n : f_.pool) {
            if (n.op != Op::InPlace || n.code == nullptr) continue;
            if (!n.code->labels.empty()) return false;
            for (const InPlaceCode::Patch& p : n.code->patches) {
                if (p.label >= 0) return false;
                if (p.local >= 0) named_in_code_[static_cast<std::size_t>(p.local)] = true;
            }
        }
        return true;
    }
    int variable(const Node& n) const {
        const int local = simple_.of(n);
        return local >= 0 && !named_in_code_[static_cast<std::size_t>(local)] ? local : -1;
    }

    void forget_below(const Node& n, Values& known) const {
        each_below(n, [&](const Node& x) {
            if (x.op == Op::Assign || x.op == Op::Update) known.erase(variable(x));
            forget_below(x, known);
        });
    }
    // What the statement writes on the way. (What it writes last, as a whole, is worked out before that.)
    void forget_written(const Node& n, Values& known) const { forget_below(n, known); }
    void remember(const Node& n, Values& known) const {
        if (n.op != Op::Assign && n.op != Op::Update) return;
        const int local = variable(n);
        if (local < 0) return;
        known.erase(local);
        if (n.op == Op::Assign && n.b->type == n.type && (is_number(*n.b) || n.b->op == Op::Number)) known[local] = n.b;
    }

    void find_at_labels() {
        at_label_.clear();
        for (bool again = true; again;) {
            again = false;
            Values now;
            bool reached = true;
            const auto goes_to = [&](int label) {
                const auto [at, is_new] = at_label_.try_emplace(label, now);
                if (is_new || std::erase_if(at->second, [&](const auto& k) {
                        const auto here = now.find(k.first);
                        return here == now.end() || here->second != k.second;
                    }) != 0) again = true;
            };
            for (const Step& s : f_.body) {
                if (s.kind == Kind::Label) {
                    if (reached) goes_to(s.label);
                    const auto at = at_label_.find(s.label);
                    reached = at != at_label_.end();
                    if (reached) now = at->second;
                }
                if (!reached) continue;
                if (s.value != nullptr) {
                    forget_written(*s.value, now);
                    remember(*s.value, now);
                }
                if ((s.kind == Kind::Branch || s.kind == Kind::Jump || s.kind == Kind::Switch) && s.label >= 0) goes_to(s.label);
                for (const Case& c : s.cases) goes_to(c.label);
                reached = s.kind != Kind::Jump && s.kind != Kind::Return && (s.kind != Kind::Switch || s.label < 0);
            }
        }
    }

    // x += 3 of a number is x = a number.
    void write_out(Node& n, const Values& known) {
        const int local = n.op == Op::Update ? variable(n) : -1;
        const auto k = known.find(local);
        if (local < 0 || k == known.end() || !is_number(*k->second) || !is_small(n.wide) || !is_number(*n.b)) return;
        Node work;
        work.op = n.binary;
        work.type = n.wide;
        Node x = *k->second;
        x.value = as(n.wide, x.value);
        x.type = n.wide;
        work.a = &x;
        work.b = n.b;
        const std::optional<std::int64_t> v = worked_out(work);
        if (!v) return;
        n.op = Op::Assign;
        n.b = f_.constant(n.type, as(n.type, *v));
        n.old_value = false;
        is_changed_ = true;
    }
    void put(Node*& n, const Values& known) {
        if (n == nullptr) return;
        if (n->op == Op::Load && variable(*n) >= 0) {
            const auto k = known.find(variable(*n));
            if (k == known.end()) return;
            const Node& v = *k->second;
            if (is_number(v) && is_small(n->type)) n = f_.constant(n->type, as(n->type, v.value));
            else if (v.type == n->type) n = copy(f_, &v);
            else return;
            is_changed_ = true;
            return;
        }
        put(n->a, known);
        put(n->b, known);
        put(n->c, known);
        for (Node*& a : n->arguments) put(a, known);
        if (n->op == Op::MakeArgument) return;
        n = made_simple(n);
    }

    // --- one tree ---
    static bool is_truth(const Node& n) { return n.op == Op::Not || n.op == Op::Compare || n.op == Op::AndAnd || n.op == Op::OrOr; }
    Node* truth_of(Node* n, Type type) {
        if (n->type == type && is_truth(*n)) return n;
        if (is_number(*n)) return f_.constant(type, n->value != 0 ? 1 : 0);
        Node* c = f_.make(Op::Compare, type, n, f_.constant(n->type, 0));
        c->relation = Relation::NotEqual;
        return c;
    }
    Node* made_simple(Node* n) {
        switch (n->op) {
        case Op::Cast: return is_small(n->type) && is_number(*n->a) ? f_.constant(n->type, as(n->type, n->a->value)) : n;
        case Op::Not: return is_number(*n->a) ? f_.constant(n->type, n->a->value == 0 ? 1 : 0) : n;
        case Op::Choose: return is_number(*n->a) && n->type != Type::Record ? (n->a->value != 0 ? n->b : n->c) : n;
        case Op::Negate: case Op::Complement:
            return is_small(n->type) && is_number(*n->a) ? f_.constant(n->type, as(n->type, n->op == Op::Negate ? -n->a->value : ~n->a->value)) : n;
        case Op::AndAnd: case Op::OrOr: {
            const bool decides = n->op == Op::OrOr;      // (what one of them has to be for the other not to matter)
            if (is_number(*n->a)) return (n->a->value != 0) == decides ? f_.constant(n->type, decides ? 1 : 0) : is_small(n->b->type) ? truth_of(n->b, n->type) : n;
            if (!is_number(*n->b)) return n;
            if ((n->b->value != 0) != decides) return is_small(n->a->type) ? truth_of(n->a, n->type) : n;
            Node* k = f_.constant(n->type, decides ? 1 : 0);
            return changes_something(*n->a) ? f_.make(Op::Comma, n->type, n->a, k) : k;
        }
        case Op::Compare: case Op::Add: case Op::Sub: case Op::Mul: case Op::Div: case Op::Mod: case Op::And: case Op::Or: case Op::Xor: case Op::Shl: case Op::Shr: {
            const std::optional<std::int64_t> v = worked_out(*n);
            return v ? f_.constant(n->type, *v) : n;
        }
        default: return n;
        }
    }
    static std::optional<std::int64_t> worked_out(const Node& n) {
        if (!is_small(n.type) || !is_number(*n.a) || !is_number(*n.b)) return std::nullopt;
        if (n.op == Op::Compare) {
            const std::int64_t a = as(n.a->type, n.a->value), b = as(n.a->type, n.b->value);
            switch (n.relation) {
            case Relation::Equal: return a == b;
            case Relation::NotEqual: return a != b;
            case Relation::Less: return a < b;
            case Relation::LessEqual: return a <= b;
            case Relation::Greater: return a > b;
            case Relation::GreaterEqual: return a >= b;
            }
            return std::nullopt;
        }
        const std::int64_t a = as(n.type, n.a->value), b = n.b->value;
        const auto by = static_cast<unsigned>(b & 31);
        switch (n.op) {
        case Op::Add: return as(n.type, a + b);
        case Op::Sub: return as(n.type, a - b);
        case Op::Mul: return as(n.type, static_cast<std::int64_t>(static_cast<std::uint64_t>(a) * static_cast<std::uint64_t>(b)));
        case Op::And: return as(n.type, a & b);
        case Op::Or: return as(n.type, a | b);
        case Op::Xor: return as(n.type, a ^ b);
        case Op::Shl: return as(n.type, static_cast<std::int64_t>(static_cast<std::uint64_t>(a) << by));
        case Op::Shr: return as(n.type, a >> by);
        case Op::Div: case Op::Mod: {
            const std::int64_t d = as(n.type, b);
            if (d == 0 || (d == -1 && a == std::numeric_limits<std::int32_t>::min())) return std::nullopt;      // (it is left to fail when it runs)
            return as(n.type, n.op == Op::Div ? a / d : a % d);
        }
        default: return std::nullopt;
        }
    }

    // Branches whose way is known go, and what is reached by none.
    void decide() {
        bool any = false;
        std::vector<Step> now;
        now.reserve(f_.body.size());
        for (Step& s : f_.body) {
            const Node* last = s.kind == Kind::Branch ? s.value : nullptr;
            while (last != nullptr && last->op == Op::Comma) last = last->b;
            if (last == nullptr || !is_number(*last)) {
                now.push_back(std::move(s));
                continue;
            }
            any = true;
            const bool jumps = (last->value != 0) == s.when;
            if (changes_something(*s.value)) {
                Step does = evaluate(s.value);
                does.line = s.line;
                now.push_back(std::move(does));
            }
            if (!jumps) continue;
            Step jump;
            jump.kind = Kind::Jump;
            jump.label = s.label;
            jump.line = s.line;
            now.push_back(std::move(jump));
        }
        f_.body = std::move(now);
        if (!any) return;
        drop_unreached();
        is_changed_ = true;
    }
    void drop_unreached() {
        for (std::size_t before = f_.body.size() + 1; before != f_.body.size();) {
            before = f_.body.size();
            std::set<int> used;
            for (const Step& s : f_.body) {
                if (s.kind == Kind::Branch || s.kind == Kind::Jump || s.kind == Kind::Switch) used.insert(s.label);
                for (const Case& c : s.cases) used.insert(c.label);
            }
            bool reached = true;
            std::erase_if(f_.body, [&](const Step& s) {
                if (s.kind == Kind::Label) {
                    if (!used.contains(s.label)) return true;
                    reached = true;
                }
                if (!reached) return true;
                reached = s.kind != Kind::Jump && s.kind != Kind::Return;
                return false;
            });
        }
    }

    static constexpr int kRounds = 32;
    Function& f_;
    const Simple simple_;
    std::vector<bool> named_in_code_;
    std::map<int, Values> at_label_;
    bool is_changed_ = false;
};

}  // namespace

void put_known_numbers(Function& f) { Numbers(f).run(); }

}  // namespace cb::build::codegen32::whole
