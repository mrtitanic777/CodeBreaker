#include "build/codegen16/wide_numbers.hpp"

#include <utility>

namespace cb::build::codegen16 {

namespace {

constexpr double kHalf = 4294967296.0;      // what a 1 in the high half stands for

bool is_number(const Node* n, std::int32_t value) { return n->op == Op::Constant && n->value == value; }

}  // namespace

Wide WideNumbers::constant(std::uint64_t value) const { return {number(static_cast<std::uint32_t>(value)), number(static_cast<std::uint32_t>(value >> 32))}; }

Wide WideNumbers::widened(Node* value, bool with_sign, Node*& first) {
    Node* const low = trees_.steady(trees_.as(trees_.as(value, with_sign ? Type::I32 : Type::U32), Type::U32), first);
    if (!with_sign) return {low, number(0)};
    return {low, sign_of({nullptr, low})};
}

Wide WideNumbers::kept(const Wide& w, Node*& first) {
    const auto stays = [&](Node* n) { return n->op == Op::Constant ? n : trees_.kept(n, first); };
    Node* const low = stays(w.low);
    return {low, stays(w.high)};
}

Wide WideNumbers::bits(Op op, const Wide& a, const Wide& b) { return {trees_.make(op, Type::U32, a.low, b.low), trees_.make(op, Type::U32, a.high, b.high)}; }
Wide WideNumbers::complement(const Wide& a) { return {trees_.make(Op::Complement, Type::U32, a.low), trees_.make(Op::Complement, Type::U32, a.high)}; }
Wide WideNumbers::negate(const Wide& a, Node*& first) { return subtract(constant(0), a, first); }

Wide WideNumbers::add(const Wide& a, const Wide& b, Node*& first) {
    Node* const low = trees_.kept(trees_.make(Op::Add, Type::U32, trees_.clone(a.low), b.low), first);
    // (a sum that is less than what it was made of went over)
    Node* const carry = trees_.make(Op::Compare, Type::I16, trees_.clone(low), a.low);
    carry->relation = Relation::Less;
    Node* const high = trees_.make(Op::Add, Type::U32, trees_.make(Op::Add, Type::U32, a.high, b.high), trees_.as(carry, Type::U32));
    return {low, trees_.kept(high, first)};
}
Wide WideNumbers::subtract(const Wide& a, const Wide& b, Node*& first) {
    Node* const borrow = trees_.make(Op::Compare, Type::I16, trees_.clone(a.low), trees_.clone(b.low));
    borrow->relation = Relation::Less;
    Node* const high = trees_.kept(trees_.make(Op::Sub, Type::U32, trees_.make(Op::Sub, Type::U32, a.high, b.high), trees_.as(borrow, Type::U32)), first);
    return {trees_.kept(trees_.make(Op::Sub, Type::U32, a.low, b.low), first), high};
}

// --- pieces of code ---

Node* WideNumbers::piece(std::initializer_list<Operand> all) {
    InlineCode code;
    for (const Operand& one : all) {
        code.bytes.insert(code.bytes.end(), one.bytes);
        if (one.local < 0) continue;
        code.in_frame.push_back({static_cast<std::uint32_t>(code.bytes.size()), one.local, one.plus});
        code.bytes.insert(code.bytes.end(), {0, 0});
        f_.locals[static_cast<std::size_t>(one.local)].is_volatile = true;
    }
    f_.keeps_frame = true;
    Node* const n = f_.make(Op::Call, Type::Void);
    n->a = f_.make(Op::CodeAddress, Type::U16);
    n->code = std::make_shared<const InlineCode>(std::move(code));
    return n;
}

Node* WideNumbers::half(int local, int plus) {
    Node* const at = f_.make(Op::LocalAddress, Type::U16);
    at->local = local;
    at->value = plus;
    return trees_.load(at, Type::U32);
}
Node* WideNumbers::put(int local, int plus, Node* value) { return trees_.store(half(local, plus)->a, Type::U32, value); }
int WideNumbers::in_frame(const Wide& w, Node*& first) {
    const int local = trees_.record_variable(8)->local;
    first = trees_.after(first, put(local, 0, w.low));
    first = trees_.after(first, put(local, 4, w.high));
    return local;
}

Wide WideNumbers::multiply(const Wide& a, const Wide& b, Node*& first) {
    if (!is_386_) return multiply_words(a, b, first);
    const int x = in_frame(a, first), y = in_frame(b, first);
    first = trees_.after(first, piece({
                                    {{0x66, 0x8B, 0x86}, x},                // mov eax,[x]
                                    {{0x66, 0xF7, 0xA6}, y},                // mul dword [y]
                                    {{0x66, 0x8B, 0xC8}},                   // mov ecx,eax
                                    {{0x66, 0x8B, 0xDA}},                   // mov ebx,edx
                                    {{0x66, 0x8B, 0x86}, x},                // mov eax,[x]
                                    {{0x66, 0x0F, 0xAF, 0x86}, y, 4},       // imul eax,[y+4]
                                    {{0x66, 0x03, 0xD8}},                   // add ebx,eax
                                    {{0x66, 0x8B, 0x86}, x, 4},             // mov eax,[x+4]
                                    {{0x66, 0x0F, 0xAF, 0x86}, y},          // imul eax,[y]
                                    {{0x66, 0x03, 0xD8}},                   // add ebx,eax
                                    {{0x66, 0x89, 0x8E}, x},                // mov [x],ecx
                                    {{0x66, 0x89, 0x9E}, x, 4},             // mov [x+4],ebx
                                }));
    return halves(x);
}

Wide WideNumbers::divide(const Wide& a, const Wide& b, bool with_sign, bool remainder, Node*& first) {
    if (with_sign) {        // (worked out without signs: the quotient has one when only one of them had, the remainder that of what is divided)
        const Wide n = kept(a, first), by = kept(b, first);
        Node* const sign = trees_.kept(sign_of(n), first);
        Node* const other = trees_.kept(sign_of(by), first);
        const Wide made = divide(turned(n, sign, first), turned(by, other, first), false, remainder, first);
        return turned(made, remainder ? trees_.clone(sign) : trees_.make(Op::Xor, Type::U32, trees_.clone(sign), trees_.clone(other)), first);
    }
    if (!is_386_) return divide_bits(a, b, remainder, first);
    const int x = in_frame(a, first), y = in_frame(b, first);
    first = trees_.after(first, piece({
                                    {{0x66, 0x8B, 0x8E}, y, 4},             // mov ecx,[y+4]
                                    {{0x66, 0x0B, 0xC9}},                   // or ecx,ecx
                                    {{0x75, 0x29}},                         // jnz by_all
                                    {{0x66, 0x8B, 0x8E}, y},                // mov ecx,[y]
                                    {{0x66, 0x33, 0xD2}},                   // xor edx,edx
                                    {{0x66, 0x8B, 0x86}, x, 4},             // mov eax,[x+4]
                                    {{0x66, 0xF7, 0xF1}},                   // div ecx
                                    {{0x66, 0x89, 0x86}, x, 4},             // mov [x+4],eax
                                    {{0x66, 0x8B, 0x86}, x},                // mov eax,[x]
                                    {{0x66, 0xF7, 0xF1}},                   // div ecx
                                    {{0x66, 0x89, 0x86}, x},                // mov [x],eax
                                    {{0x66, 0x89, 0x96}, y},                // mov [y],edx
                                    {{0xEB, 0x4D}},                         // jmp end
                                    // by_all: the quotient has 32 bits at most, so the high half of x is a remainder already
                                    {{0x66, 0x8B, 0x86}, x},                // mov eax,[x]
                                    {{0x66, 0x8B, 0x96}, x, 4},             // mov edx,[x+4]
                                    {{0x66, 0x33, 0xDB}},                   // xor ebx,ebx
                                    {{0xB9, 0x20, 0x00}},                   // mov cx,32
                                    {{0x66, 0xD1, 0xE0}},                   // next: shl eax,1
                                    {{0x66, 0xD1, 0xD2}},                   // rcl edx,1
                                    {{0x66, 0xD1, 0xD3}},                   // rcl ebx,1
                                    {{0x66, 0x3B, 0x9E}, y, 4},             // cmp ebx,[y+4]
                                    {{0x72, 0x14}},                         // jb less
                                    {{0x77, 0x07}},                         // ja more
                                    {{0x66, 0x3B, 0x96}, y},                // cmp edx,[y]
                                    {{0x72, 0x0B}},                         // jb less
                                    {{0x66, 0x2B, 0x96}, y},                // more: sub edx,[y]
                                    {{0x66, 0x1B, 0x9E}, y, 4},             // sbb ebx,[y+4]
                                    {{0x40}},                               // inc ax
                                    {{0xE2, 0xDA}},                         // less: loop next
                                    {{0x66, 0x89, 0x86}, x},                // mov [x],eax
                                    {{0x66, 0x33, 0xC0}},                   // xor eax,eax
                                    {{0x66, 0x89, 0x86}, x, 4},             // mov [x+4],eax
                                    {{0x66, 0x89, 0x96}, y},                // mov [y],edx
                                    {{0x66, 0x89, 0x9E}, y, 4},             // mov [y+4],ebx
                                }));
    return halves(remainder ? y : x);
}

Wide WideNumbers::shift(Op op, const Wide& a, bool with_sign, int by) {
    const Type type = with_sign ? Type::I32 : Type::U32;
    const auto shifted = [&](Op way, Type as, Node* n, int count) {
        return count == 0 ? n : trees_.as(trees_.make(way, as, trees_.as(n, as), f_.constant(Type::U16, count)), Type::U32);
    };
    const auto joined = [&](Node* one, Node* other) { return trees_.make(Op::Or, Type::U32, one, other); };
    if (op == Op::Shl) {
        if (by >= 32) return {number(0), shifted(Op::Shl, Type::U32, a.low, by - 32)};
        if (by == 0) return a;
        return {shifted(Op::Shl, Type::U32, trees_.clone(a.low), by), joined(shifted(Op::Shl, Type::U32, a.high, by), shifted(Op::Shr, Type::U32, a.low, 32 - by))};
    }
    if (by >= 32) return {shifted(Op::Shr, type, trees_.clone(a.high), by - 32), with_sign ? sign_of(a) : number(0)};
    if (by == 0) return a;
    return {joined(shifted(Op::Shr, Type::U32, a.low, by), shifted(Op::Shl, Type::U32, trees_.clone(a.high), 32 - by)), shifted(Op::Shr, type, a.high, by)};
}

Wide WideNumbers::shift(Op op, const Wide& a, bool with_sign, Node* by, Node*& first) {
    if (by->op == Op::Constant) return shift(op, a, with_sign, by->value & 63);
    const int x = in_frame(a, first), n = trees_.record_variable(2)->local;
    Node* const at = f_.make(Op::LocalAddress, Type::U16);
    at->local = n;
    first = trees_.after(first, trees_.store(at, Type::U16, by));
    if (!is_386_) {
        shift_bits(op, x, n, with_sign, first);
        return halves(x);
    }
    // (the processor shifts by the count's low 5 bits: 32 more is one half in the place of the other)
    first = trees_.after(first, op == Op::Shl ? piece({
                                                    {{0x8B, 0x8E}, n},                      // mov cx,[n]
                                                    {{0x66, 0x8B, 0x86}, x},                // mov eax,[x]
                                                    {{0x66, 0x8B, 0x96}, x, 4},             // mov edx,[x+4]
                                                    {{0xF6, 0xC1, 0x20}},                   // test cl,32
                                                    {{0x74, 0x06}},                         // jz less
                                                    {{0x66, 0x8B, 0xD0}},                   // mov edx,eax
                                                    {{0x66, 0x33, 0xC0}},                   // xor eax,eax
                                                    {{0x66, 0x0F, 0xA5, 0xC2}},             // less: shld edx,eax,cl
                                                    {{0x66, 0xD3, 0xE0}},                   // shl eax,cl
                                                    {{0x66, 0x89, 0x86}, x},                // mov [x],eax
                                                    {{0x66, 0x89, 0x96}, x, 4},             // mov [x+4],edx
                                                })
                                : with_sign   ? piece({
                                                    {{0x8B, 0x8E}, n},
                                                    {{0x66, 0x8B, 0x86}, x},
                                                    {{0x66, 0x8B, 0x96}, x, 4},
                                                    {{0xF6, 0xC1, 0x20}},
                                                    {{0x74, 0x07}},
                                                    {{0x66, 0x8B, 0xC2}},                   // mov eax,edx
                                                    {{0x66, 0xC1, 0xFA, 0x1F}},             // sar edx,31
                                                    {{0x66, 0x0F, 0xAD, 0xD0}},             // less: shrd eax,edx,cl
                                                    {{0x66, 0xD3, 0xFA}},                   // sar edx,cl
                                                    {{0x66, 0x89, 0x86}, x},
                                                    {{0x66, 0x89, 0x96}, x, 4},
                                                })
                                              : piece({
                                                    {{0x8B, 0x8E}, n},
                                                    {{0x66, 0x8B, 0x86}, x},
                                                    {{0x66, 0x8B, 0x96}, x, 4},
                                                    {{0xF6, 0xC1, 0x20}},
                                                    {{0x74, 0x06}},
                                                    {{0x66, 0x8B, 0xC2}},                   // mov eax,edx
                                                    {{0x66, 0x33, 0xD2}},                   // xor edx,edx
                                                    {{0x66, 0x0F, 0xAD, 0xD0}},             // less: shrd eax,edx,cl
                                                    {{0x66, 0xD3, 0xEA}},                   // shr edx,cl
                                                    {{0x66, 0x89, 0x86}, x},
                                                    {{0x66, 0x89, 0x96}, x, 4},
                                                }));
    return halves(x);
}

// --- signs and comparisons ---

// All bits set when it is negative, else none.
Node* WideNumbers::sign_of(const Wide& a) {
    return trees_.as(trees_.make(Op::Shr, Type::I32, trees_.as(trees_.clone(a.high), Type::I32), f_.constant(Type::U16, 31)), Type::U32);
}
// Its negative where `sign` has all bits set, itself where it has none.
Wide WideNumbers::turned(const Wide& a, Node* sign, Node*& first) {
    const auto again = [&] { return trees_.clone(sign); };
    return subtract(bits(Op::Xor, a, {again(), again()}), {again(), again()}, first);
}

Node* WideNumbers::compare(Relation relation, const Wide& a, const Wide& b, bool with_sign) {
    const auto of = [&](Relation r, Type type, Node* x, Node* y) {
        Node* const n = trees_.make(Op::Compare, Type::I16, trees_.as(x, type), trees_.as(y, type));
        n->relation = r;
        return n;
    };
    if (relation == Relation::Equal || relation == Relation::NotEqual) {
        const Wide other = bits(Op::Xor, a, b);
        return of(relation, Type::U32, trees_.make(Op::Or, Type::U32, other.low, other.high), number(0));
    }
    // (the low halves tell where the high ones are the same)
    Node* const n = trees_.make(Op::Choose, Type::I16, of(Relation::Equal, Type::U32, trees_.clone(a.high), trees_.clone(b.high)), of(relation, Type::U32, a.low, b.low));
    n->c = of(relation, with_sign ? Type::I32 : Type::U32, a.high, b.high);
    return n;
}
Node* WideNumbers::is_set(const Wide& a) { return compare(Relation::NotEqual, a, constant(0), false); }

Wide WideNumbers::choose(Node* test, const Way& then, const Way& otherwise, Node*& first) {
    const int local = trees_.record_variable(8)->local;
    const auto way = [&](const Way& w) {
        Node* steps = trees_.after(w.first, put(local, 0, w.value.low));
        return trees_.after(steps, put(local, 4, w.value.high));
    };
    Node* const n = trees_.make(Op::Choose, Type::U32, test, way(then));
    n->c = way(otherwise);
    first = trees_.after(first, n);
    return halves(local);
}

// --- floating numbers: one of 10 bytes holds every number of 8 ---

Wide WideNumbers::from_float(Node* value, Node*& first) {
    Node* const v = trees_.kept(trees_.as(value, Type::F80), first);
    Node* const below = trees_.make(Op::Compare, Type::I16, trees_.clone(v), number_(0));
    below->relation = Relation::Less;
    Node* const sign = trees_.kept(trees_.make(Op::Negate, Type::U32, trees_.as(below, Type::U32)), first);
    Node* const size = trees_.kept(trees_.make(Op::Absolute, Type::F80, v), first);
    Node* const high = trees_.kept(trees_.as(trees_.make(Op::Div, Type::F80, trees_.clone(size), number_(kHalf)), Type::U32), first);
    Node* const rest = trees_.make(Op::Sub, Type::F80, size, trees_.make(Op::Mul, Type::F80, trees_.as(trees_.clone(high), Type::F80), number_(kHalf)));
    return turned({trees_.kept(trees_.as(rest, Type::U32), first), high}, sign, first);
}
Node* WideNumbers::to_float(const Wide& a, bool with_sign, Type type, Node*& first) {
    if (is_number(a.high, 0)) return trees_.as(a.low, type);
    Node* const high = trees_.make(Op::Mul, Type::F80, trees_.as(trees_.as(a.high, with_sign ? Type::I32 : Type::U32), Type::F80), number_(kHalf));
    Node* const all = trees_.kept(trees_.make(Op::Add, Type::F80, high, trees_.as(a.low, Type::F80)), first);
    return trees_.as(all, type);
}

}  // namespace cb::build::codegen16
