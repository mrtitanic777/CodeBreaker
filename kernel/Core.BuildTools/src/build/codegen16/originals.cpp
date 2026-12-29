#include "build/codegen16/originals.hpp"

#include <algorithm>
#include <cstddef>
#include <unordered_map>
#include <utility>
#include <vector>

#include "build/codegen16/machine.hpp"

namespace cb::build::codegen16 {

namespace {

// What is done with a local, all in all.
struct Life {
    int given = 0;          // whole values it is given, each by a step of its own
    int changed = 0;        // any other way it is written, or its address is used
};

class Originals {
public:
    explicit Originals(Function& f) : f_(f), of_(f.locals.size()) {}

    bool run() {
        for (const Step& s : f_.body)
            if (s.value) look(*s.value, s.kind == Step::Kind::Evaluate);
        bool changed = false;
        for (Step& give : f_.body) {
            if (give.kind != Step::Kind::Evaluate || !give.value || give.value->op != Op::Assign || give.value->is_volatile || give.value->a->op != Op::LocalAddress) continue;
            const int local = give.value->a->local;
            const Local& l = f_.locals[static_cast<std::size_t>(local)];
            const Life& life = of_[static_cast<std::size_t>(local)];
            if (l.arrives() || l.is_volatile || l.is_record || life.given != 1 || life.changed != 0 || size_of(give.value->type) != l.size || !stays(*give.value->b, true)) continue;
            const Node& original = *give.value->b;
            if (!std::ranges::all_of(f_.body, [&](const Step& s) { return !s.value || &s == &give || fits(*s.value, local, original); })) continue;
            if (!f_.uses_originals && !stays(original, false)) {
                f_.originals_differ = true;
                continue;
            }
            for (Step& s : f_.body)
                if (s.value && &s != &give) put(s.value, local, original);
            give.value = nullptr;
            changed = true;
        }
        if (changed) std::erase_if(f_.body, [](const Step& s) { return s.kind == Step::Kind::Evaluate && !s.value; });
        return changed;
    }

private:
    void look(const Node& e, bool is_step) {
        const Node* a = e.a;
        if (a && a->op == Op::LocalAddress && (e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update)) {
            Life& life = of_[static_cast<std::size_t>(a->local)];
            const Local& l = f_.locals[static_cast<std::size_t>(a->local)];
            const bool whole = a->value == 0 && size_of(e.type) == l.size;
            if (e.op == Op::Assign && is_step && whole) ++life.given;
            else if (e.op != Op::Load || a->value < 0 || a->value + size_of(e.type) > l.size) ++life.changed;
            a = nullptr;
        }
        if (e.op == Op::LocalAddress) ++of_[static_cast<std::size_t>(e.local)].changed;
        for (const Node* k : {a, static_cast<const Node*>(e.b), static_cast<const Node*>(e.c)})
            if (k) look(*k, false);
        for (const Node* k : e.arguments) look(*k, false);
    }

    // Whether something else is put where the parameter was passed: another value of the same variable (webs.hpp), or what is written there as the
    // caller's frame, which is a volatile local.
    bool shares_place(std::size_t parameter) const {
        return std::ranges::any_of(f_.locals, [&](const Local& l) { return l.is_volatile || l.home == static_cast<int>(parameter); });
    }
    // Whether it gives the same value wherever the function asks for it. `all`: with what only `uses_originals` takes.
    bool stays(const Node& e, bool all) const {
        switch (e.op) {
        case Op::SegmentRegister: return e.value == CS || e.value == SS || e.value == DS;
        case Op::SegmentOf: return true;
        case Op::GlobalAddress: case Op::CodeAddress: return all;
        case Op::Load: {
            if (!all || e.is_volatile || e.a->op != Op::LocalAddress) return false;
            const auto from = static_cast<std::size_t>(e.a->local);
            const Local& l = f_.locals[from];
            return l.parameter && l.passed < 0 && !l.is_volatile && !l.is_record && of_[from].given == 0 && of_[from].changed == 0 && !shares_place(from);
        }
        case Op::Cast: return size_of(e.type) == size_of(e.a->type) && stays(*e.a, all);
        case Op::MakeFar: return stays(*e.a, all) && (e.b->op == Op::Constant || stays(*e.b, all));
        default: return false;
        }
    }
    // The part of `original` that a read of the copy wants; null when that is not simply a part of it.
    static const Node* part(const Node& original, std::int32_t at, int size) {
        if (at == 0 && size == size_of(original.type)) return &original;
        if (original.op == Op::MakeFar && size == 2) return at == 0 ? original.b : at == 2 ? original.a : nullptr;
        if (original.op == Op::Cast) return part(*original.a, at, size);
        return original.op == Op::Load ? &original : nullptr;
    }
    static bool is_read(const Node& e, int local) { return e.op == Op::Load && e.a->op == Op::LocalAddress && e.a->local == local; }
    static bool fits(const Node& e, int local, const Node& original) {
        if (is_read(e, local)) return part(original, e.a->value, size_of(e.type)) != nullptr;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && !fits(*k, local, original)) return false;
        return std::ranges::all_of(e.arguments, [&](const Node* k) { return fits(*k, local, original); });
    }
    Node* tree_of(const Node& e) {
        Node* n = f_.make(e.op, e.type);
        *n = e;
        for (Node** k : {&n->a, &n->b, &n->c})
            if (*k) *k = tree_of(**k);
        return n;
    }
    void put(Node*& e, int local, const Node& original) {
        if (is_read(*e, local)) {
            const Node& from = *part(original, e->a->value, size_of(e->type));
            const Type type = e->type;
            const std::int32_t at = e->a->value;
            Node* n = tree_of(from);
            if (from.op == Op::Load && size_of(from.type) != size_of(type)) {   // a half of it, or a byte
                n->type = type;
                n->a->value += at;
            } else if (n->type != type) {
                Node* c = f_.make(Op::Cast, type);
                c->a = n;
                n = c;
            }
            e = n;
            return;
        }
        for (Node** k : {&e->a, &e->b, &e->c})
            if (*k) put(*k, local, original);
        for (Node*& k : e->arguments) put(k, local, original);
    }

    Function& f_;
    std::vector<Life> of_;
};

}  // namespace

bool use_originals(Function& function) { return Originals(function).run(); }

Function copy_of(const Function& function) {
    Function f = function;
    std::unordered_map<const Node*, Node*> own;
    auto there = f.pool.begin();
    for (const Node& n : function.pool) own.emplace(&n, &*there++);
    const auto turn = [&](Node*& n) {
        if (n) n = own.at(n);
    };
    for (Node& n : f.pool) {
        for (Node** k : {&n.a, &n.b, &n.c}) turn(*k);
        for (Node*& k : n.arguments) turn(k);
    }
    for (Step& s : f.body) turn(s.value);
    return f;
}

}  // namespace cb::build::codegen16
