#include "build/codegen16/floats.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <utility>

#include "build/codegen16/build_tree.hpp"

namespace cb::build::codegen16 {

namespace {

constexpr std::int32_t kStackSegment = 10;   // (SS, machine.hpp)

bool has_floats(const Node& e) {
    if (is_float(e.type)) return true;
    for (const Node* k : {e.a, e.b, e.c})
        if (k && has_floats(*k)) return true;
    return std::ranges::any_of(e.arguments, [](const Node* k) { return has_floats(*k); });
}
// A function of the C is called on the way, which wants the 8087's stack for itself.
bool has_call(const Node& e) {
    if (e.op == Op::Call && !e.on_float_stack) return true;
    for (const Node* k : {e.a, e.b, e.c})
        if (k && has_call(*k)) return true;
    return std::ranges::any_of(e.arguments, [](const Node* k) { return has_call(*k); });
}

class Floats {
public:
    explicit Floats(Function& f) : f_(f), trees_(f) {}

    void run() {
        std::vector<Step> body;
        body.reserve(f_.body.size());
        for (Step& s : f_.body) {
            if (s.value && has_floats(*s.value)) {
                if (s.kind == Step::Kind::Return && is_float(s.value->type)) {   // (it stays on the stack)
                    Step first;
                    first.line = s.line;
                    first.value = both(push(s.value, 0), wait());
                    body.push_back(std::move(first));
                    s.value = nullptr;
                } else s.value = plain(s.value);
            }
            body.push_back(std::move(s));
        }
        f_.body = std::move(body);
        if (is_float(f_.result)) f_.result = Type::Void;
    }

private:
    static constexpr int kMostOnStack = 6;

    // How many values the stack holds while a part of the tree is taken apart.
    class Holding {
    public:
        Holding(int& depth, int now) : depth_(depth), before_(std::exchange(depth, now)) {}
        ~Holding() { depth_ = before_; }
        Holding(const Holding&) = delete;
        Holding& operator=(const Holding&) = delete;

    private:
        int& depth_;
        int before_;
    };

    bool by_calls() const { return f_.floats == FloatCode::Calls; }

    // --- the steps ---
    static const char* routine_of(int code) {
        switch (code) {
        case x87::kLoad32: return "flds";
        case x87::kLoad64: return "fldd";
        case x87::kLoad80: return "fldt";
        case x87::kLoadI16: return "fldw";
        case x87::kLoadI32: return "fldl";
        case x87::kLoadI64: return "fldq";
        case x87::kStore32: return "fsts";
        case x87::kStore64: return "fstd";
        case x87::kStorePop32: return "fstsp";
        case x87::kStorePop64: return "fstdp";
        case x87::kStorePop80: return "fsttp";
        case x87::kWith32 + x87::kAdd: return "fadds";
        case x87::kWith32 + x87::kMul: return "fmuls";
        case x87::kWith32 + x87::kSub: return "fsubs";
        case x87::kWith32 + x87::kSubFrom: return "fsubsr";
        case x87::kWith32 + x87::kDiv: return "fdivs";
        case x87::kWith32 + x87::kDivInto: return "fdivsr";
        case x87::kWith64 + x87::kAdd: return "faddd";
        case x87::kWith64 + x87::kMul: return "fmuld";
        case x87::kWith64 + x87::kSub: return "fsubd";
        case x87::kWith64 + x87::kSubFrom: return "fsubdr";
        case x87::kWith64 + x87::kDiv: return "fdivd";
        case x87::kWith64 + x87::kDivInto: return "fdivdr";
        case x87::kAddPop: return "fadd";
        case x87::kMulPop: return "fmul";
        case x87::kSubPop: return "fsub";
        case x87::kSubFromPop: return "fsubr";
        case x87::kDivPop: return "fdiv";
        case x87::kDivIntoPop: return "fdivr";
        case x87::kNegate: return "fchs";
        case x87::kAbsolute: return "fabs";
        case x87::kCompareTwoPop: return "fcompp";
        case x87::kPop: return "fstp";
        case x87::kZero: return "fldz";
        case x87::kOne: return "fld1";
        default: throw std::runtime_error("an instruction of the 8087 the library has no routine for");
        }
    }
    // "_aFfldd" (far code, a near address), "_aNeldd" (near code, a far one): the letters after _a tell.
    SymbolId routine(const char* name, bool far_address = false) const {
        std::string full = std::string("_a") + (f_.far_routines ? "F" : "N");
        full += far_address ? "e" : std::string(1, name[0]);
        return f_.library_name(full + (name + 1));
    }
    Node* step(int code, Node* place = nullptr) {
        Node* n = trees_.make(Op::FloatStep, Type::Void, place);
        n->value = code;
        n->is_volatile = true;   // (nothing is moved past it)
        if (by_calls()) {
            const char* const name = routine_of(code);
            n->symbol = routine(name);
            if (place) n->far_symbol = routine(name, true);
        }
        return n;
    }
    Node* wait() { return by_calls() ? nullptr : step(x87::kWait); }
    // One after the other; any may be null.
    Node* both(Node* a, Node* b) { return !b ? a : trees_.after(a, b); }

    Node* near_address(int local, int by = 0) {
        Node* n = f_.make(Op::LocalAddress, Type::U16);
        n->local = local;
        n->value = by;
        return n;
    }

    // --- loading and storing ---
    static int load_code(Type t) { return t == Type::F32 ? x87::kLoad32 : t == Type::F64 ? x87::kLoad64 : x87::kLoad80; }
    Node* load(Type t, Node* place) { return step(load_code(t), place); }
    Node* store(Type t, Node* place, bool keep) {
        if (keep && t != Type::F80) return step(t == Type::F32 ? x87::kStore32 : x87::kStore64, place);
        Node* n = step(t == Type::F32 ? x87::kStorePop32 : t == Type::F64 ? x87::kStorePop64 : x87::kStorePop80, place);
        return keep ? both(n, load(t, trees_.clone(place))) : n;
    }
    // As exact as the type is, and no more.
    Node* rounded(Type t) {
        Node* const place = trees_.variable(t);
        return both(store(t, place, false), load(t, trees_.clone(place)));
    }
    // Values of a float that are as they are in memory, for an operator that takes one from there.
    bool is_direct(const Node& e, Type in) const {
        if (e.op == Op::Cast && !by_calls() && is_float(e.a->type) && size_of(e.a->type) <= size_of(e.type)) return is_direct(*e.a, in);
        return e.op == Op::Load && (e.type == Type::F32 || e.type == Type::F64) && !has_call(*e.a) && (!by_calls() || e.type == in);
    }
    static const Node& loaded(const Node& e) { return e.op == Op::Cast ? loaded(*e.a) : e; }
    Node* with(int digit, const Node& from) {
        const Node& l = loaded(from);
        return step((l.type == Type::F32 ? x87::kWith32 : x87::kWith64) + digit, plain(l.a));
    }

    // Two values on the stack, `b` on top; gives whether it is the other way round.
    std::pair<Node*, bool> two(Node* a, Node* b, int depth) {
        if (!has_call(*b) && depth + 1 < kMostOnStack) return {both(push(a, depth), push(b, depth + 1)), false};
        Node* const place = trees_.variable(Type::F80);
        Node* n = both(push(a, depth), store(Type::F80, place, false));
        n = both(n, push(b, depth));
        return {both(n, load(Type::F80, trees_.clone(place))), true};
    }

    static std::array<int, 2> digits(Op op) {   // (the top of the stack `op` memory, and memory `op` the top)
        switch (op) {
        case Op::Add: return {x87::kAdd, x87::kAdd};
        case Op::Mul: return {x87::kMul, x87::kMul};
        case Op::Sub: return {x87::kSub, x87::kSubFrom};
        default: return {x87::kDiv, x87::kDivInto};
        }
    }
    static std::array<int, 2> pops(Op op) {   // (the one below `op` the top, and the top `op` the one below)
        switch (op) {
        case Op::Add: return {x87::kAddPop, x87::kAddPop};
        case Op::Mul: return {x87::kMulPop, x87::kMulPop};
        case Op::Sub: return {x87::kSubPop, x87::kSubFromPop};
        default: return {x87::kDivPop, x87::kDivIntoPop};
        }
    }

    // A whole number put on the stack.
    Node* push_number(Node* v, Type to) {
        const bool from_long = size_of(v->type) == 4;
        Node* n = nullptr;
        const bool by_name = v->op == Op::Load && !v->is_volatile && v->a->op != Op::LocalAddress && (v->type == Type::I16 || v->type == Type::I32) && !has_floats(*v->a);
        if (by_name) n = step(from_long ? x87::kLoadI32 : x87::kLoadI16, v->a);
        else if (v->type == Type::U32) {   // (8 bytes, the high half 0)
            Node* const place = trees_.record_variable(8);
            n = trees_.store(place, Type::U32, plain(v));
            n = both(n, trees_.store(near_address(place->local, 4), Type::U32, f_.constant(Type::U32, 0)));
            n = both(n, step(x87::kLoadI64, trees_.clone(place)));
        } else {
            const Type as = from_long || v->type == Type::U16 ? Type::I32 : Type::I16;
            Node* const place = trees_.variable(as);
            n = both(trees_.store(place, as, trees_.as(plain(v), as)), step(as == Type::I32 ? x87::kLoadI32 : x87::kLoadI16, trees_.clone(place)));
        }
        if (by_calls()) return !from_long && v->type != Type::U16 && to != Type::F32 ? both(n, as_double()) : n;
        return from_long && to == Type::F32 ? both(n, rounded(to)) : n;
    }
    // (the library's own stack tells a float from a double)
    Node* as_double() {
        Node* n = step(x87::kNegate);
        n->symbol = routine("dcvt");
        return n;
    }

    // The value on top of the stack, which holds `depth` others.
    Node* push(Node* e, int depth) {
        const Holding holding(depth_, depth);
        switch (e->op) {
        case Op::Constant: return step(e->value == 0 ? x87::kZero : x87::kOne);
        case Op::Load: return load(e->type, plain(e->a));
        case Op::Assign: return assign(e, true, depth);
        case Op::Negate: return both(push(e->a, depth), step(x87::kNegate));
        case Op::Absolute: return both(push(e->a, depth), step(x87::kAbsolute));
        case Op::Comma: return both(plain(e->a), push(e->b, depth));
        case Op::Cast: {
            if (!is_float(e->a->type)) return push_number(e->a, e->type);
            Node* const v = push(e->a, depth);
            if (size_of(e->type) < size_of(e->a->type)) return both(v, rounded(e->type));
            return by_calls() && e->a->type == Type::F32 && e->type == Type::F64 ? both(v, as_double()) : v;
        }
        case Op::Choose: {
            Node* n = trees_.make(Op::Choose, Type::Void, plain(e->a), push(e->b, depth));
            n->c = push(e->c, depth);
            return n;
        }
        case Op::Call: return called(e, depth);
        case Op::Add: case Op::Sub: case Op::Mul: case Op::Div: {
            if (is_direct(*e->b, e->type)) return both(push(e->a, depth), with(digits(e->op)[0], *e->b));
            if (is_direct(*e->a, e->type)) return both(push(e->b, depth), with(digits(e->op)[1], *e->a));
            const auto [n, turned] = two(e->a, e->b, depth);
            return both(n, step(pops(e->op)[turned ? 1 : 0]));
        }
        default: break;
        }
        return step(x87::kZero);
    }

    Node* assign(Node* e, bool keep, int depth) {
        Node* first = nullptr;
        Node* to = trees_.without_comma(plain(e->a), first);
        Node* from = e->b;
        while (from->op == Op::Cast && is_float(from->a->type) && from->type == e->type && !(by_calls() && from->a->type == Type::F32)) from = from->a;
        const bool exact = from->type == e->type;
        if (has_call(*to) || (keep && (e->type == Type::F80 || !exact))) to = trees_.steady(to, first);
        if (!keep && exact && from->op == Op::Load) return both(first, copied(to, plain(from->a), e->type, e->is_volatile || from->is_volatile));
        Node* n = push(from, depth);
        if (keep && !exact) {
            n = both(n, store(e->type, to, false));
            n = both(n, load(e->type, trees_.clone(to)));
        } else n = both(n, store(e->type, to, keep));
        return both(first, both(n, wait()));
    }
    // Its bytes are the same elsewhere.
    Node* copied(Node* to, Node* from, Type type, bool is_volatile) {
        if (type == Type::F32) return trees_.store(to, Type::I32, trees_.load(from, Type::I32, is_volatile), is_volatile);
        Node* first = nullptr;
        from = trees_.without_comma(from, first);
        if (has_call(*from) || from->op == Op::Choose) from = trees_.kept(from, first);
        if (to->op == Op::Choose) to = trees_.kept(to, first);
        Node* n = trees_.make(Op::Copy, Type::Void, to, from);
        n->value = size_of(type);
        return both(first, n);
    }

    // --- calls ---
    Node* called(Node* e, int depth) {
        Node* first = nullptr;
        if (e->on_float_stack) {
            for (std::size_t i = 0; i < e->arguments.size(); ++i) {
                if (i + 1 < e->arguments.size() && has_call(*e->arguments[i + 1])) {   // (each in the frame until all are known)
                    std::vector<Node*> places;
                    first = nullptr;
                    for (Node* a : e->arguments) {
                        places.push_back(trees_.variable(Type::F80));
                        first = both(first, both(push(a, depth), store(Type::F80, places.back(), false)));
                    }
                    for (Node* p : places) first = both(first, load(Type::F80, trees_.clone(p)));
                    break;
                }
                first = both(first, push(e->arguments[i], depth + static_cast<int>(i)));
            }
            e->arguments.clear();
        } else {
            if (e->a) e->a = plain(e->a);
            for (Node*& a : e->arguments) {
                if (!is_float(a->type)) {
                    a = plain(a);
                    continue;
                }
                const Type t = a->type;
                Node* const place = trees_.variable(t);
                Node* n = trees_.store(place, t, a);
                first = both(first, assign(n, false, depth));
                Node* const again = trees_.clone(place);
                if (t == Type::F32) a = trees_.load(again, Type::I32);
                else {
                    a = trees_.make(Op::Record, Type::Void, again);
                    a->value = size_of(t);
                }
            }
        }
        if (is_float(e->type)) e->type = Type::Void;
        return both(first, e);
    }

    // --- everything else ---
    static int mask_of(Relation r) { return r == Relation::Less || r == Relation::GreaterEqual ? 0x0100 : r == Relation::Equal || r == Relation::NotEqual ? 0x4000 : 0x4100; }
    Node* compared(Node* e) {
        Relation r = e->relation;
        Node* n = nullptr;
        if (!by_calls() && is_direct(*e->b, e->b->type)) n = both(push(e->a, depth_), with(x87::kComparePop, *e->b));
        else {
            const auto [made, turned] = two(e->a, e->b, depth_);
            n = made;
            if (!turned) r = swapped(r);
            if (!by_calls()) n = both(n, step(x87::kCompareTwoPop));
        }
        Node* status = nullptr;
        if (!by_calls() && f_.processor < 2) {   // (the 8087 gives it to memory only)
            Node* const place = trees_.variable(Type::U16);
            n = both(n, both(step(x87::kStatus, place), wait()));
            status = trees_.load(trees_.clone(place), Type::U16, true);
        } else {
            status = trees_.make(Op::FloatStatus, Type::U16);
            status->value = x87::kStatusInAx;
            status->is_volatile = true;
            if (by_calls()) status->symbol = routine("fcompp");
        }
        // (the two bits that a lower and an equal one set; both for what is no number)
        Node* const bits = trees_.make(Op::And, Type::U16, status, f_.constant(Type::U16, mask_of(r)));
        Node* const test = trees_.make(Op::Compare, e->type, bits, f_.constant(Type::U16, 0));
        test->relation = r == Relation::Less || r == Relation::LessEqual || r == Relation::Equal ? Relation::NotEqual : Relation::Equal;
        return both(n, test);
    }

    // The same without floating values: for its effect alone when it is one itself.
    Node* plain(Node* e) {
        if (!has_floats(*e)) return e;
        if (is_float(e->type)) {
            switch (e->op) {
            case Op::Assign: return assign(e, false, depth_);
            case Op::Comma: return both(plain(e->a), plain(e->b));
            case Op::Choose: {
                Node* n = trees_.make(Op::Choose, Type::Void, plain(e->a), plain(e->b));
                n->c = plain(e->c);
                return n;
            }
            case Op::Constant: return f_.constant(Type::I16, 0);
            default: return both(push(e, depth_), step(x87::kPop));
            }
        }
        if (e->op == Op::Call) return called(e, depth_);
        if (e->op == Op::Compare && is_float(e->a->type)) return compared(e);
        if (e->op == Op::Cast && is_float(e->a->type)) {
            Node* n = trees_.make(Op::Call, Type::I32);
            n->on_float_stack = true;
            n->a = trees_.make(Op::CodeAddress, f_.far_routines ? Type::Far : Type::U16);
            n->a->symbol = routine("ftol");
            return both(push(e->a, depth_), trees_.as(n, e->type));
        }
        if (e->a) e->a = plain(e->a);
        if (e->b) e->b = plain(e->b);
        if (e->c) e->c = plain(e->c);
        return e;
    }

    Function& f_;
    TreeBuilder trees_;
    int depth_ = 0;
};

}  // namespace

void take_floats_apart(Function& f) {
    if (is_float(f.result) || std::ranges::any_of(f.body, [](const Step& s) { return s.value && has_floats(*s.value); })) Floats(f).run();
}

}  // namespace cb::build::codegen16
