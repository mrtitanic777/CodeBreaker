#include "build/codegen16/step_pointers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {

namespace {

bool is_constant(const Node& e) { return e.op == Op::Constant; }
bool is_word(Type t) { return size_of(t) == 2; }
bool reaches(const Node& e) { return e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update; }

// An address: times * the counter, what the loop does not change, and a number.
struct Address {
    struct Term {
        Node* value;
        std::int32_t times;
    };
    std::int32_t times = 0;
    std::vector<Term> rest;
    SymbolId symbol = 0;         // the array of the module it is in, for a near one
    std::int32_t number = 0;
    Type type = Type::U16;
};
// The addresses that go along together, and the pointer they are reached through.
struct Group {
    Address first;
    std::vector<std::pair<Node*, std::int32_t>> uses;   // each a node that is the address, and its number
    int pointer = -1;
    bool always = false;   // one of them is reached each time round
};

class Loops {
public:
    explicit Loops(Function& f) : f_(f) {}

    void run() {
        for (std::size_t top = 0; top + 3 < f_.body.size(); ++top)
            if (f_.body[top].kind == Step::Kind::Label && f_.body[top + 1].kind == Step::Kind::Branch && find(top)) step();
    }

private:
    struct Uses {
        int reads = 0, writes = 0;
        bool is_shared = false;   // its address goes somewhere
    };
    std::vector<Uses> uses_in(std::size_t from, std::size_t to) const {
        std::vector<Uses> out(f_.locals.size());
        const auto look = [&](const auto& self, const Node& e) -> void {
            const bool direct = reaches(e) && e.a->op == Op::LocalAddress;
            if (direct) {
                Uses& u = out[static_cast<std::size_t>(e.a->local)];
                if (e.op != Op::Assign) ++u.reads;
                if (e.op != Op::Load) ++u.writes;
            } else if (e.op == Op::LocalAddress) out[static_cast<std::size_t>(e.local)].is_shared = true;
            if (e.a && !direct) self(self, *e.a);
            for (const Node* k : {e.b, e.c})
                if (k) self(self, *k);
            for (const Node* k : e.arguments) self(self, *k);
        };
        for (std::size_t s = from; s < to; ++s)
            if (f_.body[s].value) look(look, *f_.body[s].value);
        return out;
    }
    static const Node& without_casts(const Node& e) {
        const Node* n = &e;
        while (n->op == Op::Cast && is_word(n->type) && is_word(n->a->type)) n = n->a;
        return *n;
    }
    static int read_local(const Node& e) {
        const Node& n = without_casts(e);
        return n.op == Op::Load && !n.is_volatile && is_word(n.type) && n.a->op == Op::LocalAddress && n.a->value == 0 ? n.a->local : -1;
    }
    static bool leads_to(const Step& s, int label) {
        return s.kind != Step::Kind::Label && (s.label == label || std::ranges::any_of(s.cases, [&](const Case& c) { return c.label == label; }));
    }

    // `top: if (!test) goto out; ...; i += number; goto top;`, entered above only, with no loop in it.
    bool find(std::size_t top) {
        const std::vector<Step>& body = f_.body;
        const int label = body[top].label;
        if (std::ranges::count_if(body, [&](const Step& s) { return leads_to(s, label); }) != 1) return false;
        std::size_t back = top + 2;
        while (back < body.size() && !leads_to(body[back], label)) ++back;
        if (back == body.size() || body[back].kind != Step::Kind::Jump) return false;
        if (back + 1 == body.size() || body[back + 1].kind != Step::Kind::Label || body[back + 1].label != body[top + 1].label) return false;
        for (std::size_t s = top + 2; s < back; ++s) {
            if (body[s].kind != Step::Kind::Label) continue;
            for (std::size_t from = 0; from < body.size(); ++from)
                if (leads_to(body[from], body[s].label) && (from > s || from <= top)) return false;
        }
        top_ = top;
        back_ = back;
        const Step& last = body[back - 1];
        if (back - 1 <= top + 1 || last.kind != Step::Kind::Evaluate || !last.value) return false;
        const Node& step = *last.value;
        if (step.op != Op::Update || step.is_volatile || step.a->op != Op::LocalAddress || step.a->value != 0 || !is_constant(*step.b) || !is_word(step.type) ||
            (step.binary != Op::Add && step.binary != Op::Sub)) return false;
        counter_ = step.a->local;
        by_ = step.binary == Op::Add ? step.b->value : -step.b->value;
        by_ = static_cast<std::int16_t>(by_);
        const Local& l = f_.locals[static_cast<std::size_t>(counter_)];
        inside_ = uses_in(top, back);
        all_ = uses_in(0, body.size());
        return by_ != 0 && !l.is_volatile && !l.is_record && is_word(l.type) && inside_[static_cast<std::size_t>(counter_)].writes == 1 && !all_[static_cast<std::size_t>(counter_)].is_shared &&
               !has_effect(*body[top + 1].value);
    }

    // What it gives is the same each time round.
    bool stays(const Node& e) const {
        if (e.op == Op::Call || e.op == Op::Assign || e.op == Op::Update || e.op == Op::Copy || e.is_volatile) return false;
        if (e.op == Op::Div || e.op == Op::Mod) return false;   // (a division by 0 must not come earlier, or at all)
        if (e.op == Op::LocalAddress) return for_string_ && !f_.floating_stack;   // (the frame is reached through SS)
        if (e.op == Op::Load) {
            if (e.a->op != Op::LocalAddress) return false;
            const auto l = static_cast<std::size_t>(e.a->local);
            return inside_[l].writes == 0 && !all_[l].is_shared && !f_.locals[l].is_volatile && !f_.locals[l].is_record;
        }
        for (const Node* k : {e.a, e.b, e.c})
            if (k && !stays(*k)) return false;
        return e.arguments.empty();
    }
    // Adds `times` times an expression to an address. False: it is not made that way.
    bool add(Node& e, std::int32_t times, Address& to) const {
        const Node& n = without_casts(e);
        if (read_local(n) == counter_) {
            to.times += times;
            return true;
        }
        if (is_constant(n)) {
            to.number += times * n.value;
            return true;
        }
        if (is_word(n.type)) {
            if (n.op == Op::Add) return add(*n.a, times, to) && add(*n.b, times, to);
            if (n.op == Op::Sub) return add(*n.a, times, to) && add(*n.b, -times, to);
            if (n.op == Op::Mul && is_constant(*n.b)) return add(*n.a, times * n.b->value, to);
            if (n.op == Op::Shl && is_constant(*n.b) && n.b->value >= 0 && n.b->value < 16) return add(*n.a, times * (1 << n.b->value), to);
            if (n.op == Op::GlobalAddress && times == 1 && to.symbol == 0) {
                to.symbol = n.symbol;
                to.number += n.value;
                return true;
            }
        }
        if (!stays(n) || !is_word(n.type)) return false;
        to.rest.push_back({const_cast<Node*>(&n), times});
        return true;
    }
    std::optional<Address> address(Node& e) const {
        Address out;
        out.type = e.type;
        bool ok = false;
        if (e.type == Type::Far) {   // (its offset alone moves)
            Node* n = &e;
            ok = true;
            while (ok && n->op == Op::Add && n->type == Type::Far) {
                ok = is_word(n->b->type) && add(*n->b, 1, out);
                n = n->a;
            }
            if (!ok || n->op != Op::Load || !stays(*n)) return std::nullopt;
            out.rest.insert(out.rest.begin(), {n, 1});
        } else ok = is_word(e.type) && add(e, 1, out);
        out.number = static_cast<std::int16_t>(out.number);
        const std::int32_t size = out.times < 0 ? -out.times : out.times;
        if (out.type == Type::Far && !for_string_) return std::nullopt;
        if (!ok || (out.rest.empty() && out.symbol == 0) || size == 0 || size > 256 || (size == 1 && f_.favour_size && !for_string_)) return std::nullopt;
        return out;
    }
    static bool same_way(const Address& a, const Address& b) {
        return a.type == b.type && a.times == b.times && a.symbol == b.symbol &&
               std::ranges::equal(a.rest, b.rest, [](const Address::Term& x, const Address::Term& y) { return x.times == y.times && same_tree(*x.value, *y.value); });
    }
    void collect(Node& e) {
        if (reaches(e) && e.a->op != Op::LocalAddress && e.a->op != Op::GlobalAddress)
            if (const std::optional<Address> a = address(*e.a)) {
                auto g = std::ranges::find_if(groups_, [&](const Group& x) { return same_way(x.first, *a); });
                if (g == groups_.end()) {
                    groups_.push_back({*a, {}, -1});
                    g = groups_.end() - 1;
                }
                g->uses.emplace_back(e.a, a->number);
                g->always = g->always || always_;
                if (e.b) collect(*e.b);
                return;
            }
        const bool second_first = e.op == Op::Mul;
        for (Node* k : {second_first ? e.b : e.a, second_first ? e.a : e.b, e.c})
            if (k) collect(*k);
        for (Node* k : e.arguments) collect(*k);
    }

    // The loop only fills arrays or copies one, forwards: a string instruction does it (string_loops.hpp).
    bool is_for_string() {
        if (by_ != 1) return false;
        for_string_ = true;
        const auto array = [](const std::optional<Address>& a) { return a && a->symbol != 0 && a->rest.empty(); };
        bool is = false;
        for (std::size_t s = top_ + 2; s + 1 < back_; ++s) {
            const Step& step = f_.body[s];
            const Node* e = step.value;
            is = step.kind == Step::Kind::Evaluate && e && e->op == Op::Assign && !e->is_volatile && e->a->op != Op::LocalAddress && e->a->op != Op::GlobalAddress;
            if (!is) break;
            const std::optional<Address> to = address(*e->a);
            is = to && to->times == size_of(e->type);
            if (!is) break;
            const Node& value = *e->b;
            const std::optional<Address> from = value.op == Op::Load && value.a->op != Op::LocalAddress && value.a->op != Op::GlobalAddress ? address(*value.a) : std::nullopt;
            const bool one = top_ + 4 == back_;   // (the only thing it does)
            is = stays(value) || (one && array(from) && from->times == to->times && from->symbol != to->symbol && (array(to) || (to->symbol == 0 && to->rest.size() == 1 && to->rest[0].value->op == Op::LocalAddress))) ||
                 (array(to) && value.op != Op::Load && !mentions_counter(value)) || (array(to) && value.op == Op::Load && value.a->op == Op::GlobalAddress);
            if (!is) break;
        }
        for_string_ = is;
        return is;
    }
    bool mentions_counter(const Node& e) const {
        if (e.op == Op::LocalAddress && e.local == counter_) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && mentions_counter(*k)) return true;
        return std::ranges::any_of(e.arguments, [&](const Node* k) { return mentions_counter(*k); });
    }

    static bool chooses(const Node& e) {
        if (e.op == Op::Choose || e.op == Op::AndAnd || e.op == Op::OrOr) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && chooses(*k)) return true;
        return std::ranges::any_of(e.arguments, [](const Node* k) { return chooses(*k); });
    }
    // Only its test ends the loop.
    bool runs_to_its_end() const {
        const auto is_in = [&](int label) {
            for (std::size_t s = top_; s < back_; ++s)
                if (f_.body[s].kind == Step::Kind::Label && f_.body[s].label == label) return true;
            return false;
        };
        for (std::size_t s = top_ + 2; s < back_; ++s) {
            const Step& step = f_.body[s];
            if (step.kind == Step::Kind::Label || step.kind == Step::Kind::Evaluate) continue;
            if (step.kind == Step::Kind::Return || (step.label >= 0 && !is_in(step.label)) || !std::ranges::all_of(step.cases, [&](const Case& c) { return is_in(c.label); })) return false;
        }
        return true;
    }

    // The number the counter starts with, and the step that gives it.
    std::optional<std::int32_t> start(std::size_t& at) const {
        for (std::size_t s = top_; s-- > 0 && f_.body[s].kind == Step::Kind::Evaluate && f_.body[s].value;) {
            const Node& e = *f_.body[s].value;
            if (e.op == Op::Assign && e.a->op == Op::LocalAddress && e.a->local == counter_) {
                if (!is_constant(*e.b) || e.a->value != 0 || !is_word(e.type)) return std::nullopt;
                at = s;
                return static_cast<std::int16_t>(e.b->value);
            }
            if (e.op != Op::Assign || e.a->op != Op::LocalAddress || has_effect(*e.b)) return std::nullopt;
        }
        return std::nullopt;
    }
    static bool holds(Relation r, bool with_sign, std::int32_t a, std::int32_t b) {
        if (with_sign) a = static_cast<std::int16_t>(a), b = static_cast<std::int16_t>(b);
        else a &= 0xFFFF, b &= 0xFFFF;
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
    // How often it runs, when that is known; the counter does not go over.
    std::optional<std::int32_t> runs(std::int32_t from) const {
        const Step& leave = f_.body[top_ + 1];
        const Node& test = *leave.value;
        if (test.op != Op::Compare || !is_word(test.a->type) || read_local(*test.a) != counter_ || !is_constant(*test.b)) return std::nullopt;
        const Relation goes_on = leave.when ? opposite(test.relation) : test.relation;
        std::int32_t n = 0;
        for (std::int32_t v = from; holds(goes_on, is_signed(test.a->type), v, test.b->value); v += by_, ++n)
            if (n == 32767 || v < -32768 || v > 32767) return std::nullopt;
        return n > 0 ? std::optional(n) : std::nullopt;
    }

    int new_local(Type type) {
        Local l;
        l.type = type;
        l.size = size_of(type);
        f_.locals.push_back(l);
        return static_cast<int>(f_.locals.size()) - 1;
    }
    Node* address_of_local(int local) {
        Node* n = f_.make(Op::LocalAddress, Type::U16);
        n->local = local;
        return n;
    }
    Node* read(int local, Type type) {
        Node* n = f_.make(Op::Load, type);
        n->a = address_of_local(local);
        return n;
    }
    Node* made(Op op, Type type, Node* a, Node* b) {
        Node* n = f_.make(op, type);
        n->a = a;
        n->b = b;
        return n;
    }
    Node* plus(Node* a, std::int32_t number) {
        number = static_cast<std::int16_t>(number);
        if (number == 0) return a;
        return made(Op::Add, a->type, a, f_.constant(a->type == Type::Far ? Type::I16 : a->type, number));
    }
    Node* times(Node* a, std::int32_t n) {
        a = n == 1 && a->type == Type::Far ? a : a->type == Type::U16 ? a : cast(a);
        if (n == 1) return a;
        const auto u = static_cast<std::uint32_t>(n);
        if (n > 1 && (u & (u - 1)) == 0) {
            int shift = 0;
            while ((1 << shift) < n) ++shift;
            return made(Op::Shl, Type::U16, a, f_.constant(Type::U16, shift));
        }
        return made(Op::Mul, Type::U16, a, f_.constant(Type::U16, n));
    }
    Node* cast(Node* a) {
        Node* n = f_.make(Op::Cast, Type::U16);
        n->a = a;
        return n;
    }
    Step evaluate(Node* value, bool enters = false) {
        Step s;
        s.value = value;
        s.enters = enters;
        return s;
    }
    Node* symbol(const Address& a, std::int32_t number) {
        Node* n = f_.make(Op::GlobalAddress, Type::U16);
        n->symbol = a.symbol;
        n->value = number;
        return n;
    }
    // Where the addresses of a group begin.
    Node* begin(const Address& a, std::optional<std::int32_t> from) {
        const std::int32_t number = static_cast<std::int16_t>(a.number + (from ? *from * a.times : 0));
        Node* sum = nullptr;
        for (const Address::Term& t : a.rest) {
            Node* n = times(t.value, t.times);
            sum = sum ? made(Op::Add, sum->type, sum, n) : n;
        }
        if (!from) {
            Node* n = a.times == 2 ? made(Op::Add, Type::U16, read(counter_, Type::U16), read(counter_, Type::U16)) : times(read(counter_, Type::U16), a.times);
            sum = sum ? made(Op::Add, sum->type, sum, n) : n;
        }
        if (a.symbol == 0) return plus(sum, number);
        return sum ? made(Op::Add, Type::U16, sum, symbol(a, number)) : symbol(a, number);
    }
    Node* step_of(int pointer, Type type, std::int32_t by) {
        Node* n = made(Op::Update, type, address_of_local(pointer), f_.constant(type == Type::Far ? Type::I16 : type, by));
        n->binary = Op::Add;
        return n;
    }

    void step() {
        groups_.clear();
        const bool read_after = all_[static_cast<std::size_t>(counter_)].reads > inside_[static_cast<std::size_t>(counter_)].reads;
        for_string_ = !read_after && is_for_string();
        bool straight = true;
        for (std::size_t s = top_ + 2; s + 1 < back_; ++s) {
            if (f_.body[s].value) {
                always_ = straight && !chooses(*f_.body[s].value);
                collect(*f_.body[s].value);
            }
            straight = straight && f_.body[s].kind == Step::Kind::Evaluate;
        }
        if (groups_.empty()) return;
        f_.has_stepped = true;
        std::size_t first = 0;
        const std::optional<std::int32_t> from = start(first);
        std::vector<Step> before, steps;
        Step counts = f_.body[back_ - 1];
        const auto count = static_cast<std::size_t>(counter_);
        // An array of the module, gone through a known number of times: the pointer says when it ends.
        const std::optional<std::int32_t> n = from ? runs(*from) : std::nullopt;
        const auto of_module = [](const Group& g) { return g.first.symbol != 0 && g.first.rest.empty() && g.first.type != Type::Far; };
        Node* goes_on = nullptr;
        const auto fits = [&](const Group& g) {
            return of_module(g) && g.first.times > 0 && (*from + *n * by_) * g.first.times < 32768 && *from * g.first.times >= -32768;
        };
        const auto arrays = std::ranges::count_if(groups_, of_module);
        const bool forwards = n && by_ > 0;
        const bool by_index = forwards && arrays > 1 && std::ranges::all_of(groups_, [&](const Group& g) { return fits(g) && g.first.times == groups_[0].first.times; });
        // (the pointer must not go round the segment's end: each place is reached)
        const auto says_the_end = [&](const Group& g) { return forwards && arrays == 1 && fits(g) && g.always && runs_to_its_end(); };
        if (by_index) {   // several: one number that all of them are reached with
            const std::int32_t size = groups_[0].first.times;
            const int index = new_local(Type::I16);
            before.push_back(evaluate(made(Op::Assign, Type::I16, address_of_local(index), f_.constant(Type::I16, *from * size)), true));
            for (const Group& g : groups_)
                for (const auto& [e, number] : g.uses) {
                    Node* sum = made(Op::Add, Type::U16, read(index, Type::U16), symbol(g.first, number));
                    *e = *sum;
                }
            steps.push_back(evaluate(step_of(index, Type::I16, by_ * size)));
            goes_on = made(Op::Compare, Type::I16, read(index, Type::I16), f_.constant(Type::I16, (*from + *n * by_) * size));
        } else {
            for (Group& g : groups_) {
                const Type type = g.first.type == Type::Far ? Type::Far : Type::U16;
                g.pointer = new_local(type);
                before.push_back(evaluate(made(Op::Assign, type, address_of_local(g.pointer), begin(g.first, from)), true));
                for (const auto& [e, number] : g.uses) *e = *plus(read(g.pointer, type), number - g.first.number);
                steps.push_back(evaluate(step_of(g.pointer, type, by_ * g.first.times)));
                if (says_the_end(g)) goes_on = made(Op::Compare, Type::I16, read(g.pointer, Type::U16), symbol(g.first, g.first.number + (*from + *n * by_) * g.first.times));
            }
        }
        std::ranges::reverse(before);
        std::vector<Step>& body = f_.body;
        const auto at = [&](std::size_t s) { return body.begin() + static_cast<std::ptrdiff_t>(s); };
        merge(steps);
        const bool counted = counts_in_store(counts);
        if (goes_on) {
            goes_on->relation = Relation::Less;
            const std::vector<Uses> now = uses_in(0, body.size());
            const bool still = now[count].reads > 2;   // (its step and its test)
            if (still && !counted) steps.insert(steps.begin(), counts);
            Step again;
            again.kind = Step::Kind::Branch;
            again.repeats = true;
            again.label = f_.labels++;
            again.value = goes_on;
            body[back_] = again;
            body.erase(at(back_ - 1));
            body.insert(at(back_ - 1), steps.begin(), steps.end());
            body[top_ + 1] = {};
            body[top_ + 1].kind = Step::Kind::Label;
            body[top_ + 1].label = again.label;
            body.erase(at(top_));
            body.insert(at(top_), before.begin(), before.end());
            if (!still) body.erase(at(first));
            return;
        }
        if (counted) body.erase(at(back_ - 1));
        body.insert(at(back_ - 1), steps.begin(), steps.end());
        body.insert(at(top_), before.begin(), before.end());
        top_ += before.size();
    }

    // `p[i] = i; i++`, when nothing just before it asks for i: `p[i] = i++`.
    bool counts_in_store(const Step& counts) {
        const Step &last = f_.body[back_ - 2], &before = f_.body[back_ - 3];
        if (back_ - 2 <= top_ + 1 || last.kind != Step::Kind::Evaluate || !last.value || last.value->op != Op::Assign) return false;
        Node& value = *last.value->b;
        if (value.op != Op::Load || value.is_volatile || read_local(value) != counter_ || mentions_counter(*last.value->a)) return false;
        if (before.kind == Step::Kind::Evaluate && before.value && mentions_counter(*before.value)) return false;
        const Type type = value.type;
        value = *counts.value;
        value.type = type;
        value.old_value = true;
        return true;
    }

    // The steps that go into the last thing the loop does: `x = *p; p++` is `x = *p++`.
    void merge(std::vector<Step>& steps) {
        Step& last = f_.body[back_ - 2];
        if (back_ - 2 <= top_ + 1 || last.kind != Step::Kind::Evaluate || !last.value || last.value->op == Op::Call) return;
        std::erase_if(steps, [&](const Step& s) {
            const int pointer = s.value->a->local;
            int reads = 0;
            Node* found = nullptr;
            const auto look = [&](const auto& self, Node& e) -> void {
                if (e.op == Op::Choose || e.op == Op::AndAnd || e.op == Op::OrOr) reads += 2;   // (not always worked out)
                if (e.op == Op::Update && e.a->op != Op::LocalAddress) self(self, *e.a), reads += e.a->op == Op::Load || e.a->op == Op::Add ? 2 : 0;
                for (Node* k : {e.a, e.b, e.c}) {
                    if (!k) continue;
                    if (k->op == Op::LocalAddress && k->local == pointer) {
                        ++reads;
                        found = &e;
                    }
                    self(self, *k);
                }
                for (Node* k : e.arguments) self(self, *k);
            };
            look(look, *last.value);
            if (reads != 1 || found->op != Op::Load || size_of(found->type) != size_of(s.value->type)) return false;
            const Type type = found->type;
            *found = *s.value;
            found->type = type;
            found->old_value = true;
            return true;
        });
    }

    Function& f_;
    std::size_t top_ = 0, back_ = 0;   // the loop's label and the jump back to it
    bool for_string_ = false;          // the loop becomes a string instruction
    bool always_ = false;              // what is looked at is done each time round
    int counter_ = -1;
    std::int32_t by_ = 0;
    std::vector<Uses> inside_, all_;
    std::vector<Group> groups_;
};

}  // namespace

void step_pointers(Function& function) { Loops(function).run(); }

}  // namespace cb::build::codegen16
