#include "build/codegen16/string_loops.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {

namespace {

bool is_word(Type t) { return size_of(t) == 2; }
bool is_constant(const Node& e) { return e.op == Op::Constant; }

class Finder {
public:
    explicit Finder(Function& f) : f_(f) {}

    void run() {
        for (std::size_t s = 0; s + 2 < f_.body.size(); ++s)
            if (f_.body[s].kind == Step::Kind::Label) replace(s);
        if (!found_) return;
        if (std::ranges::none_of(f_.body, [](const Step& s) { return s.counts; })) f_.spare_words = 0;
        std::erase_if(f_.body, [&](const Step& s) { return s.kind == Step::Kind::Label && ways_to(s.label) == 0; });
    }

private:
    // A variable that the loop steps.
    struct Stepped {
        int local = -1;
        std::int32_t by = 0;
        Node* start = nullptr;      // what it is given just before the loop; null: it had its value before
        std::size_t given_at = 0;
        bool is_guarded = false;    // ... and that is not 0
    };

    bool find_body(std::size_t top) {
        top_ = top;
        back_ = top + 1;
        while (back_ < f_.body.size() && f_.body[back_].kind == Step::Kind::Evaluate && f_.body[back_].value) ++back_;
        if (back_ == f_.body.size()) return false;
        const Step& again = f_.body[back_];
        const int label = f_.body[top].label;
        if (again.kind != Step::Kind::Branch || !again.repeats || again.label != label || !again.value || again.value->op != Op::Compare) return false;
        return ways_to(label) == 1;
    }
    std::ptrdiff_t ways_to(int label) const {
        std::ptrdiff_t ways = 0;
        for (const Step& s : f_.body) {
            if (s.kind != Step::Kind::Label && s.label == label) ++ways;
            ways += std::ranges::count_if(s.cases, [&](const Case& c) { return c.label == label; });
        }
        return ways;
    }

    static int variable_of(const Node& e) { return e.a && e.a->op == Op::LocalAddress && e.a->value == 0 && !e.is_volatile ? e.a->local : -1; }
    Stepped* stepped(int local) {
        const auto s = std::ranges::find_if(stepped_, [&](const Stepped& x) { return x.local == local; });
        return s == stepped_.end() ? nullptr : &*s;
    }
    // `p += 2`, or `p++` where its old value is used.
    bool add_step(const Node& e) {
        const int local = variable_of(e);
        if (local < 0 || !is_constant(*e.b) || (e.binary != Op::Add && e.binary != Op::Sub) || (!is_word(e.type) && e.type != Type::Far) || stepped(local)) return false;
        const std::int32_t by = e.binary == Op::Add ? e.b->value : -e.b->value;
        stepped_.push_back({local, static_cast<std::int16_t>(by)});
        return true;
    }
    // The steps made while a tree is worked out. False: it does something else.
    bool find_steps(const Node& e) {
        if (e.op == Op::Call || e.op == Op::Assign || e.op == Op::Copy || e.is_volatile || e.op == Op::Choose || e.op == Op::AndAnd || e.op == Op::OrOr) return false;
        if (e.op == Op::Update) return e.old_value && add_step(e);
        for (const Node* k : {e.a, e.b, e.c})
            if (k && !find_steps(*k)) return false;
        return e.arguments.empty();
    }
    // How far an address moves each time round, when that is all that changes in it.
    std::optional<std::int32_t> moves(const Node& e) {
        if (e.op == Op::Load || e.op == Op::Update) {
            const int local = variable_of(e);
            if (local < 0) return std::nullopt;
            if (const Stepped* s = stepped(local)) return s->by;
            return e.op == Op::Load && stays(e) ? std::optional(0) : std::nullopt;
        }
        if (is_constant(e) || e.op == Op::GlobalAddress || e.op == Op::LocalAddress) return 0;
        if (e.op == Op::Add) {
            const std::optional<std::int32_t> a = moves(*e.a), b = moves(*e.b);
            return a && b ? std::optional(*a + *b) : std::nullopt;
        }
        if (e.op == Op::Cast && is_word(e.type) && is_word(e.a->type)) return moves(*e.a);
        return std::nullopt;
    }
    // The loop does not change it, wherever it stores.
    bool stays(const Node& e) {
        if (e.op == Op::Load) {
            const int local = variable_of(e);
            return local >= 0 && !stepped(local) && !is_shared(local) && !f_.locals[static_cast<std::size_t>(local)].is_volatile;
        }
        if (e.op == Op::Call || e.op == Op::Assign || e.op == Op::Update || e.op == Op::Copy || e.is_volatile) return false;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && !stays(*k)) return false;
        return e.arguments.empty();
    }
    static bool takes_address(const Node& e, int local) {
        const bool direct = (e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update) && e.a->op == Op::LocalAddress;
        if (e.op == Op::LocalAddress && e.local == local) return true;
        if (e.a && !direct && takes_address(*e.a, local)) return true;
        for (const Node* k : {e.b, e.c})
            if (k && takes_address(*k, local)) return true;
        return std::ranges::any_of(e.arguments, [&](const Node* k) { return takes_address(*k, local); });
    }
    bool is_shared(int local) const {
        return std::ranges::any_of(f_.body, [&](const Step& s) { return s.value && takes_address(*s.value, local); });
    }
    static bool mentions(const Node& e, int local) {
        if (e.op == Op::LocalAddress && e.local == local) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && mentions(*k, local)) return true;
        return std::ranges::any_of(e.arguments, [&](const Node* k) { return mentions(*k, local); });
    }

    // What the stepped variables hold when the loop begins.
    void find_starts() {
        first_ = top_;
        while (first_ > 0) {
            const Step& s = f_.body[first_ - 1];
            if (s.kind != Step::Kind::Evaluate || !s.value || s.value->op != Op::Assign) break;
            Stepped* const v = stepped(variable_of(*s.value));
            if (!v || v->start || has_effect(*s.value->b) || std::ranges::any_of(stepped_, [&](const Stepped& o) { return mentions(*s.value->b, o.local); })) break;
            v->start = s.value->b;
            v->given_at = first_ - 1;
            v->is_guarded = s.enters;
            --first_;
        }
    }
    // Nothing reads it after the loop.
    bool is_done_with(const Stepped& v) const {
        const auto l = static_cast<std::size_t>(v.local);
        if (f_.locals[l].is_volatile || f_.locals[l].is_record || f_.locals[l].home >= 0 || is_shared(v.local)) return false;
        bool before = false;
        for (std::size_t s = 0; s < f_.body.size(); ++s) {
            if ((s >= top_ && s <= back_) || (v.start && s == v.given_at) || !f_.body[s].value || !mentions(*f_.body[s].value, v.local)) continue;
            if (s > back_) return false;
            before = true;
        }
        if (!before) return true;
        for (std::size_t to = 0; to < top_; ++to) {   // (is there a way back to what stands before it?)
            if (f_.body[to].kind != Step::Kind::Label) continue;
            for (std::size_t s = back_ + 1; s < f_.body.size(); ++s)
                if (f_.body[s].kind != Step::Kind::Label &&
                    (f_.body[s].label == f_.body[to].label || std::ranges::any_of(f_.body[s].cases, [&](const Case& c) { return c.label == f_.body[to].label; }))) return false;
        }
        return true;
    }
    // The branch before the loop goes past it when the variable is 0.
    bool is_asked_before(int local) const {
        if (first_ == 0 || f_.body[first_ - 1].kind != Step::Kind::Branch) return false;
        const Step& guard = f_.body[first_ - 1];
        const Node& test = *guard.value;
        if (test.op == Op::Load) return variable_of(test) == local && is_word(test.type) && !guard.when;
        if (test.op != Op::Compare || test.a->op != Op::Load || variable_of(*test.a) != local || !is_word(test.a->type) || !is_constant(*test.b) || test.b->value != 0) return false;
        switch (guard.when ? opposite(test.relation) : test.relation) {   // (this holds when the loop is entered)
        case Relation::NotEqual: case Relation::Less: case Relation::Greater: return true;
        default: return false;
        }
    }

    // How often the loop runs: never 0 times.
    Node* find_count() {
        const Step& again = f_.body[back_];
        const Node& test = *again.value;
        const Relation goes_on = again.when ? test.relation : opposite(test.relation);
        if (test.a->op != Op::Load || !is_word(test.a->type)) return nullptr;
        const Stepped* const v = stepped(variable_of(*test.a));
        if (!v) return nullptr;
        if (goes_on == Relation::NotEqual && is_constant(*test.b) && test.b->value == 0 && v->by == -1) {
            counter_ = v->local;
            if (v->start) {
                if (is_constant(*v->start) ? static_cast<std::uint16_t>(v->start->value) == 0 : !v->is_guarded) return nullptr;
                return v->start;
            }
            if (!is_asked_before(v->local)) return nullptr;
            Node* n = f_.make(Op::Load, Type::U16);
            *n = *test.a;
            return n;
        }
        if (goes_on != Relation::Less || !v->start || v->by <= 0) return nullptr;
        const Node &from = *v->start, &to = *test.b;
        if (from.op != to.op || (from.op != Op::Constant && from.op != Op::GlobalAddress) || from.symbol != to.symbol || from.type == Type::Far) return nullptr;
        const std::int32_t length = to.value - from.value;
        if (length <= 0 || length > 0xFFFF || length % v->by != 0) return nullptr;
        return f_.constant(Type::U16, length / v->by);
    }

    // The address as it is the first time round.
    Node* at_start(const Node& e) {
        if ((e.op == Op::Load || e.op == Op::Update) && variable_of(e) >= 0) {
            const Stepped* const v = stepped(variable_of(e));
            if (v && v->start) return v->start;
            Node* n = f_.make(Op::Load, e.type);
            n->a = e.a;
            return n;
        }
        Node* n = f_.make(e.op, e.type);
        *n = e;
        if (e.a && e.op != Op::Load) n->a = at_start(*e.a);
        if (e.b) n->b = at_start(*e.b);
        return n;
    }
    // A near address that is an array of the module and a number: its symbol. 0: it is something else.
    static SymbolId array_of(const Node& e, std::int32_t& at) {
        if (e.type == Type::Far) return 0;
        if (e.op == Op::GlobalAddress) {
            at += e.value;
            return e.symbol;
        }
        if (e.op != Op::Add) return 0;
        const Node &number = is_constant(*e.a) ? *e.a : *e.b, &other = is_constant(*e.a) ? *e.b : *e.a;
        if (!is_constant(number)) return 0;
        at += number.value;
        return array_of(other, at);
    }
    static bool is_in_frame(const Node& e) {
        const Node* n = &e;
        while (n->op == Op::Add && is_constant(*n->b)) n = n->a;
        return n->op == Op::LocalAddress;
    }
    static bool reads_names(const Node& e, SymbolId but) {   // only what the module holds, and not that array
        if (e.op == Op::Load && e.a->op != Op::LocalAddress) return !e.is_volatile && e.a->op == Op::GlobalAddress && e.a->type != Type::Far && e.a->symbol != but;
        if (e.op == Op::Call || e.op == Op::Assign || e.op == Op::Update || e.op == Op::Copy || e.op == Op::Div || e.op == Op::Mod) return false;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && e.op != Op::Load && !reads_names(*k, but)) return false;
        return e.arguments.empty();
    }
    // A name of the module as one address, not a sum.
    Node* joined(Node* address) {
        std::int32_t at = 0;
        const SymbolId symbol = array_of(*address, at);
        if (symbol == 0) return address;
        Node* n = f_.make(Op::GlobalAddress, Type::U16);
        n->symbol = symbol;
        n->value = at;
        return n;
    }

    Node* string_of(const Node& store, Node* count) {
        const int size = size_of(store.type);
        const std::optional<std::int32_t> by = moves(*store.a);
        if (!by || *by != size || (size != 1 && size != 2 && size != 4)) return nullptr;
        Node* to = joined(at_start(*store.a));
        std::int32_t ignored = 0;
        const SymbolId array = array_of(*to, ignored);
        const Node& value = *store.b;
        if (size == 4) {   // a 0, a word at a time
            if (!is_constant(value) || value.value != 0) return nullptr;
            Node* twice = f_.make(Op::Add, Type::U16);
            if (is_constant(*count)) twice = f_.constant(Type::U16, count->value * 2);
            else {
                twice->a = count;
                twice->b = count;
            }
            return made(Op::Fill, to, f_.constant(Type::U16, 0), twice);
        }
        const Node* from = &value;
        if (from->op == Op::Load && from->a->op != Op::LocalAddress && !from->is_volatile && size_of(from->type) == size) {   // one array to another
            const std::optional<std::int32_t> along = moves(*from->a);
            if (along && *along == size) {
                Node* const source = joined(at_start(*from->a));
                const SymbolId other = array_of(*source, ignored);
                if (other == 0 || other == array || (array == 0 && (!is_in_frame(*to) || f_.floating_stack))) return nullptr;
                Node* n = made(Op::Move, to, source, count);
                n->value = size;
                return n;
            }
        }
        if (value.type == Type::Far || size_of(value.type) != size) return nullptr;
        const bool known = is_constant(*count);
        if (std::ranges::any_of(stepped_, [&](const Stepped& v) { return mentions(value, v.local); })) return nullptr;
        if (!stays(value) && !(known && array != 0 && names_stay(value) && reads_names(value, array))) return nullptr;
        return made(Op::Fill, to, store.b, count);
    }
    // (the locals in a value that reads names of the module too)
    bool names_stay(const Node& e) {
        if (e.op == Op::Load) return e.a->op != Op::LocalAddress || stays(e);
        for (const Node* k : {e.a, e.b, e.c})
            if (k && !names_stay(*k)) return false;
        return true;
    }
    Node* made(Op op, Node* to, Node* from, Node* count) {
        Node* n = f_.make(op, Type::Void);
        n->a = to;
        n->b = from;
        n->c = count;
        return n;
    }

    void replace(std::size_t top) {
        if (!find_body(top)) return;
        stepped_.clear();
        std::vector<const Node*> stores;
        bool steps_only = false;
        for (std::size_t s = top_ + 1; s < back_; ++s) {
            const Node& e = *f_.body[s].value;
            if (e.op == Op::Update && variable_of(e) >= 0) {
                if (!add_step(e)) return;
                steps_only = true;
            } else {
                if (steps_only || e.op != Op::Assign || e.is_volatile || e.a->op == Op::LocalAddress || e.a->op == Op::GlobalAddress || !find_steps(*e.a) || !find_steps(*e.b)) return;
                stores.push_back(&e);
            }
        }
        if (stores.empty()) return;
        find_starts();
        Node* const count = find_count();
        if (!count || !std::ranges::all_of(stepped_, [&](const Stepped& v) { return is_done_with(v); })) return;
        std::vector<Step> strings;
        std::vector<SymbolId> arrays;
        for (const Node* store : stores) {
            Node* const n = string_of(*store, count);
            if (!n) return;
            std::int32_t ignored = 0;
            const SymbolId array = array_of(*n->a, ignored);
            if (stores.size() > 1 && (n->op != Op::Fill || array == 0 || !stays(*n->b) || std::ranges::find(arrays, array) != arrays.end())) return;   // (one could write over the other)
            arrays.push_back(array);
            Step s;
            s.value = n;
            strings.push_back(s);
        }
        // (every variable that was stepped has gone: each was used for the stores and the count alone)
        for (const Stepped& v : stepped_)
            if (v.local != counter_ && std::ranges::none_of(stores, [&](const Node* s) { return mentions(*s, v.local); }) && !mentions(*f_.body[back_].value, v.local)) return;
        const auto at = [&](std::size_t s) { return f_.body.begin() + static_cast<std::ptrdiff_t>(s); };
        f_.body.erase(at(first_), at(back_ + 1));
        f_.body.insert(at(first_), strings.rbegin(), strings.rend());   // (Microsoft C 8 has the last one first)
        found_ = true;
    }

    Function& f_;
    std::size_t top_ = 0, back_ = 0, first_ = 0;   // the loop's label, its last step, and the first of what is given for it
    int counter_ = -1;
    bool found_ = false;
    std::vector<Stepped> stepped_;
};

}  // namespace

void find_string_loops(Function& function) { Finder(function).run(); }

}  // namespace cb::build::codegen16
