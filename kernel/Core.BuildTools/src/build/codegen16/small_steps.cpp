#include "build/codegen16/small_steps.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

#include "build/codegen16/build_tree.hpp"
#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {

namespace {

constexpr std::int32_t kStackSegment = 10;   // (SS, machine.hpp)

class SmallSteps {
public:
    explicit SmallSteps(Function& f) : f_(f) {}

    void run() {
        const std::vector<Step> body = std::exchange(f_.body, {});
        for (const Step& s : body) {
            std::ranges::fill(in_use_, std::size_t{0});   // (what a step kept is not wanted after it)
            line_ = s.line;
            switch (s.kind) {
            case Step::Kind::Evaluate: effects(*s.value); break;
            case Step::Kind::Label: put_label(s.label); break;
            case Step::Kind::Jump: jump(s.label); break;
            case Step::Kind::Branch: branch(*s.value, s.label, s.when); break;
            case Step::Kind::Return: {
                Node* const v = s.value ? operand(*s.value) : nullptr;
                step(Step::Kind::Return).value = v;
                break;
            }
            case Step::Kind::Switch: {
                Node* const v = operand(*s.value);
                Step& made = step(Step::Kind::Switch);
                made.value = v;
                made.label = s.label;
                made.cases = s.cases;
                break;
            }
            }
        }
    }

private:
    Step& step(Step::Kind kind) {
        Step& s = f_.body.emplace_back();
        s.kind = kind;
        s.line = line_;
        return s;
    }
    void put_label(int label) { step(Step::Kind::Label).label = label; }
    void jump(int label) { step(Step::Kind::Jump).label = label; }
    void evaluate(Node* n) { step(Step::Kind::Evaluate).value = n; }
    Node* make(Op op, Type type, Node* a = nullptr, Node* b = nullptr) {
        Node* n = f_.make(op, type);
        n->a = a;
        n->b = b;
        return n;
    }

    int line_ = 0;      // of the step that is taken apart

    // A variable of the frame that this step has not used yet.
    int variable(int size) {
        const std::size_t kind = size == 1 ? 0 : size == 2 ? 1 : 2;
        if (in_use_[kind] == made_[kind].size()) {
            Local l;
            l.size = size;
            l.type = size == 1 ? Type::U8 : size == 2 ? Type::U16 : Type::Void;
            f_.locals.push_back(l);
            made_[kind].push_back(static_cast<int>(f_.locals.size()) - 1);
        }
        return made_[kind][in_use_[kind]++];
    }
    Node* at(int local, Type type, int by = 0) {
        Node* a = f_.make(Op::LocalAddress, Type::U16);
        a->local = local;
        a->value = by;
        return make(Op::Load, type, a);
    }
    void put(int local, Type type, Node* value) { evaluate(make(Op::Assign, type, at(local, type)->a, value)); }
    Node* kept(Node* value) {
        const int local = variable(size_of(value->type));
        put(local, value->type, value);
        return at(local, value->type);
    }

    // The value in a variable of this step's own, or a number.
    Node* operand(const Node& e) {
        Node* v = value(e);
        return v->op == Op::Constant || is_kept(*v) ? v : kept(v);
    }
    bool is_kept(const Node& v) const {
        return v.op == Op::Load && !v.is_volatile && v.a->op == Op::LocalAddress && std::ranges::any_of(made_, [&](const std::vector<int>& of) { return std::ranges::find(of, v.a->local) != of.end(); });
    }
    // An address, to read or write through.
    Node* place(const Node& e) {
        if (e.op == Op::LocalAddress || e.op == Op::GlobalAddress) return copy(e);
        Node* v = operand(e);
        if (v->op == Op::Constant) v = kept(v);
        if (!f_.floating_stack || size_of(e.type) != 2 || !starts_in_frame(e)) return v;
        Node* stack = f_.make(Op::SegmentRegister, Type::U16);   // (the stack is no part of the data's segment)
        stack->value = kStackSegment;
        return kept(make(Op::MakeFar, Type::Far, kept(stack), v));
    }
    static bool starts_in_frame(const Node& e) {
        switch (e.op) {
        case Op::LocalAddress: return true;
        case Op::Comma: return starts_in_frame(*e.b);
        case Op::Choose: return starts_in_frame(*e.b) || starts_in_frame(*e.c);
        case Op::Add: case Op::Sub: return starts_in_frame(*e.a) || (e.op == Op::Add && starts_in_frame(*e.b));
        case Op::Cast: return starts_in_frame(*e.a);
        default: return false;
        }
    }
    Node* copy(const Node& e) {
        Node* n = f_.make(e.op, e.type);
        *n = e;
        return n;
    }

    // `v`, a number or a variable, as another type.
    Node* as(Node* v, Type type) {
        if (v->type == type) return v;
        const int from = size_of(v->type), to = size_of(type);
        if (v->op == Op::Constant) v = kept(v);
        if (to <= from) return at(v->a->local, type, v->a->value);
        if (from == 1 && to == 4) v = as(v, is_signed(v->type) ? Type::I16 : Type::U16);
        return kept(make(Op::Cast, type, v));
    }

    Node* binary(Op op, Type type, Node* a, Node* b) {
        if (type == Type::Far) {   // (its offset only)
            if (a->op == Op::Constant) a = kept(a);
            Node* const offset = kept(make(op, Type::U16, as(a, Type::U16), as(b, Type::U16)));
            return kept(make(Op::MakeFar, Type::Far, at(a->a->local, Type::U16, a->a->value + 2), offset));
        }
        const bool shifts = op == Op::Shl || op == Op::Shr;
        if (size_of(type) == 1) {
            const Type wide = is_signed(type) ? Type::I16 : Type::U16;
            return as(binary(op, wide, as(a, wide), shifts ? b : as(b, wide)), type);
        }
        if (a->op == Op::Constant) a = kept(a);
        return kept(make(op, type, a, b));
    }

    Node* compared(const Node& e) {
        Node* a = operand(*e.a);
        Node* b = operand(*e.b);
        if (size_of(a->type) == 1) {
            const Type narrow = a->type;
            a = as(a, Type::I16);
            b = as(as(b, narrow), Type::I16);
        }
        if (a->op == Op::Constant) a = kept(a);
        Node* n = make(Op::Compare, Type::I16, a, b);
        n->relation = e.relation;
        return n;
    }

    void branch(const Node& e, int label, bool when) {
        switch (e.op) {
        case Op::Not: branch(*e.a, label, !when); return;
        case Op::Comma:
            effects(*e.a);
            branch(*e.b, label, when);
            return;
        case Op::AndAnd: case Op::OrOr:
            if ((e.op == Op::OrOr) == when) {   // (either of them decides)
                branch(*e.a, label, when);
                branch(*e.b, label, when);
            } else {
                const int past = f_.labels++;
                branch(*e.a, past, !when);
                branch(*e.b, label, when);
                put_label(past);
            }
            return;
        case Op::Constant:
            if ((e.value != 0) == when) jump(label);
            return;
        default: break;
        }
        Node* test = nullptr;
        if (e.op == Op::Compare) test = compared(e);
        else {
            Node* v = operand(e);
            if (v->op == Op::Constant) v = kept(v);
            if (size_of(v->type) == 1) v = as(v, Type::I16);
            test = make(Op::Compare, Type::I16, v, f_.constant(v->type, 0));
            test->relation = Relation::NotEqual;
        }
        Step& s = step(Step::Kind::Branch);
        s.value = test;
        s.label = label;
        s.when = when;
    }

    // One of two values, in the same variable.
    template <class First, class Second>
    Node* either(Type type, const Node& test, const First& first, const Second& second) {
        const int no = f_.labels++, end = f_.labels++, result = variable(size_of(type));
        branch(test, no, false);
        put(result, type, first());
        jump(end);
        put_label(no);
        put(result, type, second());
        put_label(end);
        return at(result, type);
    }

    // What it gives: a number, an address, a variable, or an operator on those.
    Node* value(const Node& e) {
        switch (e.op) {
        case Op::Constant: case Op::LocalAddress: case Op::GlobalAddress: case Op::CodeAddress: case Op::SegmentOf: case Op::SegmentRegister: return copy(e);
        case Op::Load: {
            Node* n = copy(e);
            n->a = place(*e.a);
            return kept(n);
        }
        case Op::Assign: {
            Node* n = copy(e);
            n->a = place(*e.a);
            n->b = as(operand(*e.b), e.type);
            Node* const given = n->b;
            evaluate(n);
            return given;
        }
        case Op::Update: {
            Node* const to = place(*e.a);
            Node* const by = operand(*e.b);
            Node* read = make(Op::Load, e.type, to);
            read->is_volatile = e.is_volatile;
            Node* const now = kept(read);
            Node* const made = binary(e.binary, e.type, now, by);
            Node* write = make(Op::Assign, e.type, copy(*to), made);
            write->is_volatile = e.is_volatile;
            evaluate(write);
            return e.old_value ? now : made;
        }
        case Op::Negate: case Op::Complement: case Op::Absolute: {
            Node* v = operand(*e.a);
            if (v->op == Op::Constant) v = kept(v);
            if (size_of(e.type) == 1) return as(kept(make(e.op, Type::I16, as(v, Type::I16))), e.type);
            return kept(make(e.op, e.type, as(v, e.type)));
        }
        case Op::Add: case Op::Sub: case Op::Mul: case Op::Div: case Op::Mod: case Op::And: case Op::Or: case Op::Xor: case Op::Shl: case Op::Shr: {
            Node* const a = operand(*e.a);
            Node* const b = operand(*e.b);
            return binary(e.op, e.type, a, b);
        }
        case Op::RotateLeft: case Op::RotateRight: {
            Node* v = operand(*e.a);
            if (v->op == Op::Constant) v = kept(v);
            Node* const n = make(e.op, e.type, as(v, e.type), as(operand(*e.b), Type::U16));
            n->symbol = e.symbol;
            return kept(n);
        }
        case Op::Not: case Op::Compare: case Op::AndAnd: case Op::OrOr:
            return either(e.type, e, [&] { return f_.constant(e.type, 1); }, [&] { return f_.constant(e.type, 0); });
        case Op::Choose: return either(e.type, *e.a, [&] { return as(operand(*e.b), e.type); }, [&] { return as(operand(*e.c), e.type); });
        case Op::Comma:
            effects(*e.a);
            return value(*e.b);
        case Op::Cast: return as(operand(*e.a), e.type);
        case Op::HugeStep: {
            Node* n = copy(e);
            n->a = operand(*e.a);
            if (n->a->op == Op::Constant) n->a = kept(n->a);
            return kept(n);
        }
        case Op::MakeFar: {
            Node* segment = operand(*e.a);
            Node* offset = operand(*e.b);
            if (segment->op == Op::Constant) segment = kept(segment);
            if (offset->op == Op::Constant) offset = kept(offset);
            return kept(make(Op::MakeFar, Type::Far, as(segment, Type::U16), as(offset, Type::U16)));
        }
        case Op::Scan: {
            Node* n = copy(e);
            n->a = place(*e.a);
            n->c = operand(*e.c);
            return kept(n);
        }
        case Op::FloatStatus: return kept(copy(e));
        case Op::Call: return kept(called(e));
        case Op::Copy: case Op::Fill: case Op::Move: case Op::Record: case Op::MakeArgument: case Op::FloatStep: break;
        }
        effects(e);
        return f_.constant(Type::I16, 0);
    }

    Node* whole(const Node& e) {
        Node* const n = copy(e);
        for (Node** k : {&n->a, &n->b, &n->c})
            if (*k) *k = whole(**k);
        for (Node*& k : n->arguments) k = whole(*k);
        return n;
    }

    Node* called(const Node& e) {
        Node* n = copy(e);
        if (e.a && e.a->op != Op::CodeAddress) n->a = operand(*e.a);
        const auto one = [&](Node*& a) {
            if (a->op == Op::Record) {
                Node* record = copy(*a);
                record->a = place(*a->a);
                if (has_call(*a->a)) {      // (what a function gives in storage of its own is lost with the next call of it)
                    Node* const mine = TreeBuilder(f_).record_variable(record->value);
                    Node* const put = make(Op::Copy, Type::Void, mine, record->a);
                    put->value = record->value;
                    evaluate(put);
                    record->a = f_.make(Op::LocalAddress, Type::U16);
                    record->a->local = mine->local;
                }
                a = record;
            } else if (a->op == Op::MakeArgument) {
                a = whole(*a);      // (it is made while the others are pushed)
            } else a = operand(*a);
        };
        // (in the order they are pushed)
        if (e.pascal) std::ranges::for_each(n->arguments, one);
        else std::ranges::for_each(n->arguments.rbegin(), n->arguments.rend(), one);
        return n;
    }

    // What is done for its effect alone.
    void effects(const Node& e) {
        switch (e.op) {
        case Op::Call: evaluate(called(e)); return;
        case Op::FloatStep: {
            Node* n = copy(e);
            if (e.a) n->a = place(*e.a);
            evaluate(n);
            return;
        }
        case Op::FloatStatus: value(e); return;
        case Op::Copy: case Op::Move: case Op::Fill: {
            Node* n = copy(e);
            n->a = place(*e.a);
            n->b = e.op == Op::Fill ? operand(*e.b) : place(*e.b);
            if (e.c) n->c = operand(*e.c);
            evaluate(n);
            return;
        }
        case Op::AndAnd: case Op::OrOr: {
            const int end = f_.labels++;
            branch(*e.a, end, e.op == Op::OrOr);
            effects(*e.b);
            put_label(end);
            return;
        }
        case Op::Choose: {
            const int no = f_.labels++, end = f_.labels++;
            branch(*e.a, no, false);
            effects(*e.b);
            jump(end);
            put_label(no);
            effects(*e.c);
            put_label(end);
            return;
        }
        case Op::Comma:
            effects(*e.a);
            effects(*e.b);
            return;
        case Op::Assign: case Op::Update: value(e); return;
        case Op::Load:
            if (e.is_volatile) value(e);
            else effects(*e.a);
            return;
        default:
            for (const Node* k : {e.a, e.b, e.c})
                if (k) effects(*k);
        }
    }

    Function& f_;
    std::array<std::vector<int>, 3> made_;       // the variables of 1, 2 and 4 bytes ...
    std::array<std::size_t, 3> in_use_ = {};     // ... and how many of them this step uses
};

bool has_effects(const Node& e) {
    if (e.op == Op::Call || e.op == Op::Assign || e.op == Op::Update || (e.op == Op::Load && e.is_volatile)) return true;
    return std::ranges::any_of(std::array{e.a, e.b, e.c}, [](const Node* k) { return k && has_effects(*k); });
}

class ChangesApart {
public:
    explicit ChangesApart(Function& f) : f_(f), trees_(f) {}

    // `wanted`: the value is used.
    void look(Node*& at, bool wanted) {
        Node& e = *at;
        const bool of_comma = e.op == Op::Comma, for_effect = !wanted && (of_comma || e.op == Op::AndAnd || e.op == Op::OrOr || e.op == Op::Choose);
        if (e.a) look(e.a, !(of_comma));
        if (e.b) look(e.b, !for_effect);
        if (e.c) look(e.c, !for_effect);
        for (Node*& k : e.arguments) look(k, true);
        if (e.op == Op::Update && apart(e, wanted)) at = made_of(e);
    }

private:
    bool apart(const Node& e, bool wanted) const {
        if (wanted && e.is_volatile) return true;
        if (size_of(e.type) != 4 || e.type == Type::Far) return false;
        const bool shifts = e.binary == Op::Shl || e.binary == Op::Shr;
        const bool by_routine = e.binary == Op::Mul || e.binary == Op::Div || e.binary == Op::Mod || (shifts && !(e.b->op == Op::Constant && e.b->value == 1));
        return by_routine && ((wanted && e.old_value) || (has_effects(*e.a) && f_.processor >= 3));
    }
    Node* made_of(const Node& e) {
        Node* first = nullptr;
        Node* const to = trees_.steady(trees_.without_comma(e.a, first), first);
        Node* const by = gives_the_same_again(*e.b) ? e.b : trees_.kept(e.b, first);
        Node* now = trees_.load(trees_.clone(to), e.type, e.is_volatile);
        if (e.old_value || e.is_volatile) now = trees_.kept(now, first);
        Node* made = trees_.make(e.binary, e.type, now, by);
        if (e.is_volatile && !e.old_value) made = trees_.kept(made, first);
        Node* const put = trees_.store(to, e.type, made, e.is_volatile);
        if (!e.old_value && !e.is_volatile) return trees_.after(first, put);
        return trees_.after(trees_.after(first, put), trees_.clone(e.old_value ? now : made));
    }

    Function& f_;
    TreeBuilder trees_;
};

}  // namespace

void take_in_small_steps(Function& f) { SmallSteps(f).run(); }

void take_changes_apart(Function& f) {
    ChangesApart changes(f);
    for (Step& s : f.body)
        if (s.value) changes.look(s.value, s.kind != Step::Kind::Evaluate);
}

}  // namespace cb::build::codegen16
