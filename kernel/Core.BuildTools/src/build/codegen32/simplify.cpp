#include "build/codegen32/simplify.hpp"

#include <algorithm>
#include <bit>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace cb::build::codegen32 {

using codegen16::is_signed;
using codegen16::size_of;
using codegen16::Step;

namespace {

std::int32_t fit(std::int32_t v, Type t) {
    switch (t) {
    case Type::I8: return static_cast<std::int8_t>(v);
    case Type::U8: return static_cast<std::uint8_t>(v);
    case Type::I16: return static_cast<std::int16_t>(v);
    case Type::U16: return static_cast<std::uint16_t>(v);
    default: return v;
    }
}
bool is_number(const Node* n) { return n->op == Op::Constant; }
bool on_low_bits(Op op) { return op == Op::Add || op == Op::Sub || op == Op::Mul || op == Op::And || op == Op::Or || op == Op::Xor || op == Op::Negate || op == Op::Complement; }

class Simplifier {
public:
    explicit Simplifier(Function& f) : f_(f) {}

    void run() {
        drop_unreached();
        turn_loops();
        find_variables();
        for (Step& s : f_.body) {
            if (s.value == nullptr) continue;
            if (s.kind == Step::Kind::Evaluate && s.value->op == Op::Update) s.value->old_value = false;
            written_out(s.value);
        }
        find_pairs();
        // Again as long as something is found: a test that is decided takes stores away with it, and what is worked out may be a number then.
        const bool has_ways = std::ranges::any_of(f_.body, [](const Step& s) { return s.kind == Step::Kind::Label; });
        for (int round = 0; round < kRounds; ++round) {
            is_changed_ = round == 0 && has_ways;
            if (has_ways) find_known_at_labels();
            known_.clear();
            for (Step& s : f_.body) {
                if (s.kind == Step::Kind::Label) known_ = std::move(at_label_[s.label]);
                if (s.value == nullptr) continue;
                forget_written(s.value, known_);
                put_known(s.value);
                s.value = of(s.value);
                remember(s.value, known_);
            }
            decide();
            if (!is_changed_) break;
        }
        join_returns();
    }

private:
    // How many steps go to each label.
    std::map<int, int> uses() const {
        std::map<int, int> used;
        for (const Step& s : f_.body) {
            if (s.kind == Step::Kind::Branch || s.kind == Step::Kind::Jump || s.kind == Step::Kind::Switch) ++used[s.label];
            for (const auto& c : s.cases) ++used[c.label];
        }
        return used;
    }
    void drop_unreached() {
        for (std::size_t before = f_.body.size() + 1; before != f_.body.size();) {
            before = f_.body.size();
            const std::map<int, int> used = uses();
            bool reached = true;
            std::erase_if(f_.body, [&](const Step& s) {
                if (s.kind == Step::Kind::Label) {
                    if (!used.contains(s.label)) return true;
                    reached = true;
                }
                if (!reached) return true;
                reached = s.kind != Step::Kind::Jump && s.kind != Step::Kind::Return;
                return false;
            });
        }
    }
    Node* whole_copy(const Node* n) {
        if (n == nullptr) return nullptr;
        Node* c = f_.make(n->op, n->type);
        *c = *n;
        c->a = whole_copy(n->a);
        c->b = whole_copy(n->b);
        c->c = whole_copy(n->c);
        for (Node*& a : c->arguments) a = whole_copy(a);
        return c;
    }
    // while (c) x; is if (c) do x; while (c);
    void turn_loops() {
        for (std::size_t i = 0; i + 2 < f_.body.size(); ++i) {      // (a branch over a jump is a branch)
            Step &branch = f_.body[i], &jump = f_.body[i + 1];
            if (branch.kind != Step::Kind::Branch || jump.kind != Step::Kind::Jump || f_.body[i + 2].kind != Step::Kind::Label || f_.body[i + 2].label != branch.label) continue;
            branch.label = jump.label;
            branch.when = !branch.when;
            f_.body.erase(f_.body.begin() + static_cast<std::ptrdiff_t>(i) + 1);
        }
        for (std::size_t i = 0; i + 1 < f_.body.size(); ++i) {
            if (f_.body[i].kind != Step::Kind::Label || f_.body[i + 1].kind != Step::Kind::Branch) continue;
            const Step top = f_.body[i], test = f_.body[i + 1];
            std::size_t end = i + 2;
            while (end < f_.body.size() && !(f_.body[end].kind == Step::Kind::Label && f_.body[end].label == test.label)) ++end;
            if (end >= f_.body.size() || end < i + 3 || f_.body[end - 1].kind != Step::Kind::Jump || f_.body[end - 1].label != top.label) continue;
            if (end == i + 3) {      // (nothing but the test)
                f_.body[i + 1].label = top.label;
                f_.body[i + 1].when = !test.when;
                f_.body.erase(f_.body.begin() + static_cast<std::ptrdiff_t>(i) + 2);
                continue;
            }
            const int again = f_.labels++;
            Step back = test;
            back.value = whole_copy(test.value);
            back.label = again;
            back.when = !test.when;
            Step begin = top;
            begin.label = again;
            f_.body[end - 1] = back;
            f_.body.insert(f_.body.begin() + static_cast<std::ptrdiff_t>(end) - 1, top);      // (for those that go on from inside)
            f_.body[i] = test;
            f_.body[i + 1] = begin;
        }
        drop_unreached();
    }
    // if (c) return 1; return 2; as it was written. Two returns that only meet because a test between them, or a part of the test before them, was decided
    // stay a branch (measured).
    static bool is_of_two(const Node* n) { return n->op == Op::AndAnd || n->op == Op::OrOr; }
    void find_pairs() {
        for (std::size_t i = 0; i + 3 < f_.body.size(); ++i) {
            const Step& first = f_.body[i];
            if (first.kind == Step::Kind::Branch && f_.body[i + 1].kind == Step::Kind::Return && f_.body[i + 2].kind == Step::Kind::Label && f_.body[i + 2].label == first.label
                && f_.body[i + 3].kind == Step::Kind::Return) pairs_.emplace(first.label, is_of_two(first.value));
        }
    }
    // if (c) return 1; return 2; is return c ? 1 : 2;
    void join_returns() {
        std::map<int, int> used = uses();
        const auto gives_number = [](const Step& s) { return s.kind == Step::Kind::Return && s.value != nullptr && is_number(s.value); };
        for (std::size_t i = 0; i + 3 < f_.body.size(); ++i) {
            const Step first = f_.body[i];
            const Step &then = f_.body[i + 1], &label = f_.body[i + 2], &other = f_.body[i + 3];
            if (first.kind != Step::Kind::Branch || !gives_number(then) || label.kind != Step::Kind::Label || label.label != first.label || used[label.label] != 1 || !gives_number(other)
                || then.value->type != other.value->type) continue;
            if (const auto pair = pairs_.find(label.label); pair == pairs_.end() || (pair->second && !is_of_two(first.value))) continue;
            Node* n = f_.make(Op::Choose, then.value->type);
            n->a = first.value;
            n->b = first.when ? other.value : then.value;
            n->c = first.when ? then.value : other.value;
            n->value = 1;      // (made of statements: lower.cpp)
            f_.body[i + 3].value = n;
            f_.body.erase(f_.body.begin() + static_cast<std::ptrdiff_t>(i), f_.body.begin() + static_cast<std::ptrdiff_t>(i) + 3);
        }
    }

    // Branches whose way is known go, and what is reached by none.
    void decide() {
        bool any = false;
        for (std::size_t i = 0; i < f_.body.size(); ++i) {
            Step& s = f_.body[i];
            if (s.kind != Step::Kind::Branch) continue;
            const Node* last = s.value;
            while (last->op == Op::Comma) last = last->b;
            if (!is_number(last)) continue;
            any = true;
            const bool jumps = (last->value != 0) == s.when;
            const bool does_something = changes_something(s.value);
            if (!does_something && !jumps) {
                f_.body.erase(f_.body.begin() + static_cast<std::ptrdiff_t>(i--));
                continue;
            }
            Step jump;
            jump.kind = Step::Kind::Jump;
            jump.label = s.label;
            jump.line = s.line;
            jump.block = s.block;
            if (!does_something) {
                s = jump;
                continue;
            }
            s.kind = Step::Kind::Evaluate;
            s.label = -1;
            s.when = true;
            s.repeats = s.leaves = false;
            if (jumps) f_.body.insert(f_.body.begin() + static_cast<std::ptrdiff_t>(++i), jump);
        }
        if (!any) return;
        drop_unreached();
        is_changed_ = true;
    }

    // --- the values of variables ---
    // What is known of variables at a place: the number, the name or the other variable that the only store that reaches it puts there. Two stores that both
    // reach it say nothing, not even of the same number, and neither does one beside a way on which nothing was stored (measured).
    using Values = std::map<int, const Node*>;

    void find_known_at_labels() {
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
                if (s.kind == Step::Kind::Label) {
                    if (reached) goes_to(s.label);
                    const auto at = at_label_.find(s.label);
                    reached = at != at_label_.end();
                    if (reached) now = at->second;
                }
                if (!reached) continue;
                if (s.value != nullptr) {
                    forget_written(s.value, now);
                    remember(s.value, now);
                }
                if (s.kind == Step::Kind::Branch || s.kind == Step::Kind::Jump || s.kind == Step::Kind::Switch) goes_to(s.label);
                for (const auto& c : s.cases) goes_to(c.label);
                reached = s.kind != Step::Kind::Jump && s.kind != Step::Kind::Return && s.kind != Step::Kind::Switch;
            }
        }
        // (what a register held when the function began, or behind a call, is read where it is there)
        for (auto& [label, values] : at_label_)
            std::erase_if(values, [&](const auto& k) { return k.second->op == Op::Load && f_.locals[static_cast<std::size_t>(variable(k.second))].left_in >= 0; });
    }

    // Those whose address is not used and that are always read and written whole.
    void find_variables() {
        simple_.assign(f_.locals.size(), true);
        for (std::size_t i = 0; i < f_.locals.size(); ++i)
            if (f_.locals[i].is_record || f_.locals[i].is_volatile) simple_[i] = false;
        for (const Step& s : f_.body) look(s.value);
    }
    void look(const Node* n) {
        if (n == nullptr) return;
        const bool whole = (n->op == Op::Load || n->op == Op::Assign || n->op == Op::Update) && n->a->op == Op::LocalAddress && n->a->value == 0
                           && size_of(n->type) == f_.locals[static_cast<std::size_t>(n->a->local)].size && !n->is_volatile;
        if (n->op == Op::LocalAddress) simple_[static_cast<std::size_t>(n->local)] = false;
        if (!whole) look(n->a);
        look(n->b);
        look(n->c);
        for (const Node* a : n->arguments) look(a);
    }
    int variable(const Node* n) const {      // the simple variable a load, an assignment or a change is of
        return n->a != nullptr && n->a->op == Op::LocalAddress && simple_[static_cast<std::size_t>(n->a->local)] ? n->a->local : -1;
    }
    // x += y of a variable is x = x + y.
    void written_out(Node* n) {
        if (n == nullptr) return;
        if (n->op == Op::Update && !n->old_value && variable(n) >= 0) {
            Node* x = f_.make(Op::Load, n->type);
            x->a = copy(n->a);
            n->b = two(n->binary, n->type, x, n->b);
            n->op = Op::Assign;
        }
        written_out(n->a);
        written_out(n->b);
        written_out(n->c);
        for (Node* a : n->arguments) written_out(a);
    }
    void written_in(const Node* n, std::set<int>& all) const {
        if (n == nullptr) return;
        if ((n->op == Op::Assign || n->op == Op::Update) && variable(n) >= 0) all.insert(variable(n));
        written_in(n->a, all);
        written_in(n->b, all);
        written_in(n->c, all);
        for (const Node* a : n->arguments) written_in(a, all);
    }
    void forget(int local, Values& known) const {
        known.erase(local);
        std::erase_if(known, [&](const auto& k) { return k.second->op == Op::Load && variable(k.second) == local; });
    }
    Node* copy(const Node* n) {
        Node* c = f_.make(n->op, n->type);
        *c = *n;
        if (n->a != nullptr) c->a = copy(n->a);
        return c;
    }
    void forget_written(const Node* root, Values& known) const {
        std::set<int> written;
        const bool plain = (root->op == Op::Assign || root->op == Op::Update) && variable(root) >= 0;     // (its value is worked out before it is written)
        written_in(plain ? root->b : root, written);
        for (const int w : written) forget(w, known);
    }
    void put_known(Node*& n) {
        if (n == nullptr) return;
        if (n->op == Op::Load && variable(n) >= 0) {
            const auto k = known_.find(variable(n));
            if (k != known_.end()) {
                Node* v = copy(k->second);
                if (v->type != n->type) {
                    if (v->op == Op::Constant) {
                        v->value = fit(v->value, n->type);
                        v->type = n->type;
                    } else v = cast(v, n->type);
                }
                n = v;
                is_changed_ = true;
            }
            return;
        }
        put_known(n->a);
        put_known(n->b);
        put_known(n->c);
        for (Node*& a : n->arguments) put_known(a);
    }
    void remember(const Node* n, Values& known) const {
        if ((n->op != Op::Assign && n->op != Op::Update) || variable(n) < 0) return;
        const int local = variable(n);
        forget(local, known);
        if (n->op != Op::Assign) return;
        const Node* v = n->b;
        if (v->op == Op::Constant || v->op == Op::GlobalAddress || (v->op == Op::Load && variable(v) >= 0 && variable(v) != local && size_of(v->type) == size_of(n->type))) known[local] = v;
    }

    // --- one tree ---
    Node* cast(Node* n, Type to) {
        Node* c = f_.make(Op::Cast, to);
        c->a = n;
        return c;
    }
    Node* two(Op op, Type type, Node* a, Node* b) {
        Node* n = f_.make(op, type);
        n->a = a;
        n->b = b;
        return n;
    }

    Node* of(Node* n) {
        if (n == nullptr) return nullptr;
        n->a = of(n->a);
        n->b = of(n->b);
        n->c = of(n->c);
        for (Node*& a : n->arguments) a = of(a);
        switch (n->op) {
        case Op::Cast: return conversion(n);
        case Op::Negate:
            if (is_number(n->a)) return f_.constant(n->type, fit(static_cast<std::int32_t>(0u - static_cast<std::uint32_t>(n->a->value)), n->type));
            if (n->a->op == Op::Negate) return n->a->a;
            return n;
        case Op::Complement:
            if (is_number(n->a)) return f_.constant(n->type, fit(~n->a->value, n->type));
            if (n->a->op == Op::Complement) return n->a->a;
            return n;
        case Op::Add: case Op::Sub: case Op::Mul: case Op::Div: case Op::Mod: case Op::And: case Op::Or: case Op::Xor: case Op::Shl: case Op::Shr: return binary(n);
        case Op::Update:
            if (n->binary == Op::Mul && is_number(n->b) && n->b->value > 0 && std::has_single_bit(static_cast<std::uint32_t>(n->b->value)) && !n->old_value) {
                n->binary = Op::Shl;
                n->b = f_.constant(Type::U32, std::countr_zero(static_cast<std::uint32_t>(n->b->value)));
            }
            return n;
        case Op::Compare:
            if (is_number(n->a) && is_number(n->b)) return f_.constant(Type::I32, holds(*n) ? 1 : 0);
            if (is_number(n->a) && !is_number(n->b)) {
                std::swap(n->a, n->b);
                n->relation = codegen16::swapped(n->relation);
            }
            return n;
        case Op::Not: return is_number(n->a) ? f_.constant(n->type, n->a->value == 0 ? 1 : 0) : n;
        case Op::AndAnd: case Op::OrOr: return both_or_one(n);
        case Op::Choose: return is_number(n->a) ? (n->a->value != 0 ? n->b : n->c) : n;
        default: return n;
        }
    }

    // a && b, a || b, where one of them is a number.
    Node* both_or_one(Node* n) {
        const bool decides = n->op == Op::OrOr;      // (what one of them has to be for the other not to matter)
        const auto number = [&](const Node* x) { return is_number(x) ? std::optional(x->value != 0) : std::nullopt; };
        const std::optional<bool> a = number(n->a), b = number(n->b);
        if (a) return *a == decides ? f_.constant(n->type, decides ? 1 : 0) : truth_of(n->b, n->type);
        if (!b) return n;
        if (*b != decides) return truth_of(n->a, n->type);
        Node* k = f_.constant(n->type, decides ? 1 : 0);
        return changes_something(n->a) ? two(Op::Comma, n->type, n->a, k) : k;
    }
    // 0 or 1.
    Node* truth_of(Node* n, Type type) {
        if (n->type == type && (n->op == Op::Not || n->op == Op::Compare || n->op == Op::AndAnd || n->op == Op::OrOr)) return n;
        if (is_number(n)) return f_.constant(type, n->value != 0 ? 1 : 0);
        Node* c = two(Op::Compare, type, n, f_.constant(n->type, 0));
        c->relation = codegen16::Relation::NotEqual;
        return c;
    }

    static bool holds(const Node& n) {
        using codegen16::Relation;
        const std::int32_t x = n.a->value, y = n.b->value;
        const bool less = is_signed(n.a->type) ? x < y : static_cast<std::uint32_t>(x) < static_cast<std::uint32_t>(y);
        switch (n.relation) {
        case Relation::Equal: return x == y;
        case Relation::NotEqual: return x != y;
        case Relation::Less: return less;
        case Relation::LessEqual: return less || x == y;
        case Relation::Greater: return !less && x != y;
        case Relation::GreaterEqual: return !less;
        }
        return false;
    }
    Node* conversion(Node* n) {
        Node* a = n->a;
        const int to = size_of(n->type), from = size_of(a->type);
        if (n->type == a->type) return a;
        if (is_number(a)) return f_.constant(n->type, fit(a->value, n->type));
        if (to == 4 && from == 4) {
            // (only these look at the sign of their own type)
            if (a->op == Op::Shr || a->op == Op::Div || a->op == Op::Mod || a->op == Op::Load || a->op == Op::Cast) return n;
            if (a->op == Op::Update && (a->binary == Op::Shr || a->binary == Op::Div || a->binary == Op::Mod)) return n;
            a->type = n->type;
            return a;
        }
        if (to <= from) {
            if (a->op == Op::Cast) {      // the low part of what was made wider or narrower
                n->a = a->a;
                return conversion(n);
            }
            if (to < from) {
                if (on_low_bits(a->op)) {
                    a->type = n->type;
                    a->a = conversion(cast(a->a, n->type));
                    if (a->b != nullptr) a->b = conversion(cast(a->b, n->type));
                    return a->b != nullptr ? binary(a) : a;
                }
                if (a->op == Op::Shl) {
                    a->type = n->type;
                    a->a = conversion(cast(a->a, n->type));
                    return a;
                }
                if (a->op == Op::Load && variable(a) < 0) {
                    a->type = n->type;
                    return a;
                }
            }
            return n;
        }
        // made wider: what is wider already without a sign is the same with one
        if (a->op == Op::Cast && size_of(a->a->type) < from && (is_signed(a->type) == is_signed(a->a->type) || !is_signed(a->a->type))) {
            n->a = a->a;
            return conversion(n);
        }
        return n;
    }

    Node* binary(Node* n) {
        Node *&a = n->a, *&b = n->b;
        const bool changes = n->op == Op::Add || n->op == Op::Mul || n->op == Op::And || n->op == Op::Or || n->op == Op::Xor;
        if (is_number(a) && is_number(b)) {
            if (Node* k = worked_out(n)) return k;
            return n;
        }
        if (changes && is_number(a)) std::swap(a, b);
        if (!is_number(b)) {
            if (n->op == Op::Mul && a->op == Op::Negate && b->op == Op::Negate) {
                a = a->a;
                b = b->a;
            }
            return n;
        }
        const std::int32_t v = b->value;
        const std::int32_t ones = fit(-1, n->type);
        switch (n->op) {
        case Op::Add: case Op::Sub: if (v == 0) return a; break;
        case Op::Mul:
            if (v == 1) return a;
            if (v == 0 && !changes_something(a)) return b;
            if (v == -1) {
                Node* m = f_.make(Op::Negate, n->type);
                m->a = a;
                return m;
            }
            break;
        case Op::Div:
            if (v == 1) return a;
            if (!is_signed(n->type) && v != 0 && std::has_single_bit(static_cast<std::uint32_t>(v))) return two(Op::Shr, n->type, a, f_.constant(Type::U32, std::countr_zero(static_cast<std::uint32_t>(v))));
            break;
        case Op::Mod:
            if (v == 1 && !changes_something(a)) return f_.constant(n->type, 0);
            if (!is_signed(n->type) && v != 0 && std::has_single_bit(static_cast<std::uint32_t>(v))) return binary(two(Op::And, n->type, a, f_.constant(n->type, v - 1)));
            break;
        case Op::And:
            if (v == ones) return a;
            if (v == 0 && !changes_something(a)) return b;
            break;
        case Op::Or:
            if (v == 0) return a;
            if (v == ones && !changes_something(a)) return b;
            break;
        case Op::Xor:
            if (v == 0) return a;
            if (v == ones) {
                Node* m = f_.make(Op::Complement, n->type);
                m->a = a;
                return a->op == Op::Complement ? a->a : m;
            }
            break;
        case Op::Shl: case Op::Shr: if (v == 0) return a; break;
        default: break;
        }
        // (x op 3) op 5
        if ((n->op == Op::And || n->op == Op::Or || n->op == Op::Xor || n->op == Op::Mul) && a->op == n->op && a->type == n->type && is_number(a->b)) {
            Node* k = two(n->op, n->type, a->b, b);
            n->b = worked_out(k);
            n->a = a->a;
            return binary(n);
        }
        if ((n->op == Op::Shl || (n->op == Op::Shr && size_of(n->type) == 4)) && a->op == n->op && a->type == n->type && is_number(a->b) && v >= 0 && a->b->value >= 0 && v + a->b->value < size_of(n->type) * 8) {
            n->b = f_.constant(Type::U32, v + a->b->value);
            n->a = a->a;
            return n;
        }
        return n;
    }

    Node* worked_out(const Node* n) {
        const std::int32_t sa = fit(n->a->value, n->type), sb = n->b->value;
        const auto a = static_cast<std::uint32_t>(sa), b = static_cast<std::uint32_t>(n->op == Op::Shl || n->op == Op::Shr ? sb : fit(sb, n->type));
        const bool with_sign = is_signed(n->type);
        std::uint32_t r = 0;
        switch (n->op) {
        case Op::Add: r = a + b; break;
        case Op::Sub: r = a - b; break;
        case Op::Mul: r = a * b; break;
        case Op::And: r = a & b; break;
        case Op::Or: r = a | b; break;
        case Op::Xor: r = a ^ b; break;
        case Op::Div: case Op::Mod: {
            const auto ib = static_cast<std::int32_t>(b);
            if (b == 0 || (with_sign && ib == -1)) return nullptr;
            r = with_sign ? static_cast<std::uint32_t>(n->op == Op::Div ? sa / ib : sa % ib) : n->op == Op::Div ? a / b : a % b;
            break;
        }
        case Op::Shl: r = a << (b & 31); break;
        case Op::Shr: r = with_sign ? static_cast<std::uint32_t>(sa >> (b & 31)) : a >> (b & 31); break;
        default: return nullptr;
        }
        return f_.constant(n->type, fit(static_cast<std::int32_t>(r), n->type));
    }

    Function& f_;
    std::vector<bool> simple_;
    static constexpr int kRounds = 32;
    Values known_;
    std::map<int, Values> at_label_;
    bool is_changed_ = false;
    std::map<int, bool> pairs_;      // the labels between two returns that belong together, and whether the test before them had two parts
};

}  // namespace

bool changes_something(const Node* n) {
    if (n == nullptr) return false;
    if (n->op == Op::Assign || n->op == Op::Update || n->op == Op::Call || n->op == Op::Copy || n->is_volatile) return true;
    return changes_something(n->a) || changes_something(n->b) || changes_something(n->c);
}

bool same_tree(const Node* a, const Node* b) {
    if (a == nullptr || b == nullptr) return a == b;
    if (a->op != b->op || a->type != b->type || a->value != b->value || a->local != b->local || a->symbol != b->symbol || a->binary != b->binary || a->relation != b->relation) return false;
    if (changes_something(a) || changes_something(b)) return false;
    return same_tree(a->a, b->a) && same_tree(a->b, b->b) && same_tree(a->c, b->c);
}

void simplify(Function& f) { Simplifier(f).run(); }

}  // namespace cb::build::codegen32
